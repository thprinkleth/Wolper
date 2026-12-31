//! Memory-mapped, lazily decompressed view of a package on disk.
//!
//! [`PackageFile::open`] maps the file, reads the summary and expands only the
//! chunk(s) that cover the header tables. Export payloads are read on demand
//! with [`PackageFile::export_data`]; each compressed chunk is expanded at
//! most once and cached, so browsing a 100 MiB package costs a few hundred
//! KiB until an object is actually looked at. The view is immutable and
//! `Sync`: threads can read different exports concurrently. For editing,
//! [`PackageFile::load`] materialises the eager [`Package`].

use std::borrow::Cow;
use std::path::{Path, PathBuf};
use std::sync::{Arc, Mutex, OnceLock};

use crate::flags::compression;
use crate::image::Image;
use crate::io::{Error, Reader, Result};
use crate::package::{read_compressed_chunk, CompressedChunk, ObjectExport, Package, Summary};
use crate::payloads::Payloads;

/// A chunk's expansion, computed at most once.
type ChunkCache = OnceLock<std::result::Result<Vec<u8>, Error>>;

/// The blocks a chunk is compressed in, each expanding to `size` bytes but the last.
struct Blocks {
    size: usize,
    places: Vec<Block>,
}

struct Block {
    offset: usize,
    stored: usize,
    size: usize,
}

pub struct PackageFile {
    path: PathBuf,
    image: Image,
    /// Summary and header tables; `export_data` is empty.
    tables: Package,
    /// Chunks sorted by uncompressed offset, each with its expansion cache.
    chunks: Vec<(CompressedChunk, ChunkCache)>,
    /// Where each chunk's blocks lie, read once: in the browser every read of the file is a trip to another thread.
    blocks: Vec<OnceLock<Result<Blocks>>>,
    /// The blocks `read_copy` expanded last, by chunk and block, the latest at the end.
    recent: Mutex<Vec<((usize, usize), Arc<Vec<u8>>)>>,
    obscured: bool,
}

impl PackageFile {
    pub fn open(path: impl AsRef<Path>) -> Result<PackageFile> {
        let path = path.as_ref().to_path_buf();
        let image = Image::open(std::fs::File::open(&path)?)?;
        let summary = read_summary(&image)?;
        let obscured = summary.compression_flags & compression::OBSCURED != 0;
        let mut chunks: Vec<CompressedChunk> = summary.compressed_chunks.clone();
        chunks.sort_by_key(|c| c.uncompressed_offset);
        let ctype = summary.compression_flags & compression::TYPE_MASK;
        if !chunks.is_empty() && ctype != compression::LZO {
            return Err(Error::Compression(format!(
                "unsupported compression flags {:#x} (only LZO is implemented)",
                summary.compression_flags
            )));
        }
        let mut pf = PackageFile {
            path,
            image,
            tables: Package::default(),
            blocks: chunks.iter().map(|_| OnceLock::new()).collect(),
            chunks: chunks.into_iter().map(|c| (c, OnceLock::new())).collect(),
            recent: Mutex::default(),
            obscured,
        };
        let header_len = summary.total_header_size.max(0) as usize;
        let header = pf.read_copy(0, header_len)?;
        let mut tables = Package::parse_header(&header, summary)?;
        tables.was_compressed = !pf.chunks.is_empty();
        pf.tables = tables;
        Ok(pf)
    }

    pub fn path(&self) -> &Path {
        &self.path
    }

    /// Summary and tables (no payloads).
    pub fn tables(&self) -> &Package {
        &self.tables
    }

    pub fn summary(&self) -> &Summary {
        &self.tables.summary
    }

    /// Size of the uncompressed file image.
    pub fn image_len(&self) -> usize {
        match self.chunks.last() {
            Some((c, _)) => ((c.uncompressed_offset + c.uncompressed_size) as usize).max(self.image.len()),
            None => self.image.len(),
        }
    }

    fn raw(&self, offset: usize, end: usize) -> Result<Cow<'_, [u8]>> {
        self.image.get(offset, end).ok_or(Error::UnexpectedEof { at: offset, wanted: end.saturating_sub(offset), len: self.image.len() })
    }

    /// Payload of export `i`.
    pub fn export_data(&self, i: usize) -> Result<Cow<'_, [u8]>> {
        let e = self.tables.exports.get(i).ok_or_else(|| Error::Format(format!("no export {i}")))?;
        self.read_range(e.serial_offset.max(0) as usize, e.serial_size.max(0) as usize)
    }

    /// `len` bytes at `offset` of the uncompressed file image. Borrowed when
    /// the range lies in the raw file or inside one cached chunk.
    pub fn read_range(&self, offset: usize, len: usize) -> Result<Cow<'_, [u8]>> {
        let end = offset + len;
        if self.chunks.is_empty() {
            return self.raw(offset, end);
        }
        // Bytes before the first chunk (the summary) are stored raw.
        let first = self.chunks[0].0.uncompressed_offset as usize;
        if end <= first {
            return self.raw(offset, end);
        }
        let mut out: Option<Vec<u8>> = None;
        let mut pos = offset;
        if pos < first {
            let mut v = Vec::with_capacity(len);
            v.extend_from_slice(&self.raw(pos, first)?);
            out = Some(v);
            pos = first;
        }
        while pos < end {
            let ci = self.chunk_at(pos).ok_or(Error::UnexpectedEof { at: pos, wanted: end - pos, len: self.image_len() })?;
            let (c, _) = &self.chunks[ci];
            let data = self.chunk_data(ci)?;
            let c_start = c.uncompressed_offset as usize;
            let rel = pos - c_start;
            let take = (end - pos).min(data.len() - rel);
            if out.is_none() && take == end - pos {
                return Ok(Cow::Borrowed(&data[rel..rel + take]));
            }
            out.get_or_insert_with(|| Vec::with_capacity(len)).extend_from_slice(&data[rel..rel + take]);
            pos += take;
        }
        Ok(Cow::Owned(out.unwrap_or_default()))
    }

    fn chunk_at(&self, pos: usize) -> Option<usize> {
        let i = self.chunks.partition_point(|(c, _)| (c.uncompressed_offset as usize) <= pos);
        if i == 0 {
            return None;
        }
        let (c, _) = &self.chunks[i - 1];
        let start = c.uncompressed_offset as usize;
        (pos < start + c.uncompressed_size as usize).then_some(i - 1)
    }

    fn chunk_data(&self, i: usize) -> Result<&[u8]> {
        let (c, cell) = &self.chunks[i];
        let r = cell.get_or_init(|| {
            let start = c.compressed_offset.max(0) as usize;
            let stored = self.raw(start, start + c.compressed_size.max(0) as usize)?;
            let dec = read_compressed_chunk(&mut Reader::new(&stored), self.obscured)?;
            if dec.len() != c.uncompressed_size as usize {
                return Err(Error::Compression(format!("chunk size mismatch: summary {} vs header {}", c.uncompressed_size, dec.len())));
            }
            Ok(dec)
        });
        match r {
            Ok(v) => Ok(v),
            Err(e) => Err(e.clone()),
        }
    }

    /// As [`PackageFile::read_range`], for a reader that keeps what it reads: only the blocks the range lies in are
    /// expanded, and only the last few of those are kept.
    pub fn read_copy(&self, offset: usize, len: usize) -> Result<Vec<u8>> {
        let end = offset + len;
        let first = self.chunks.first().map_or(end, |(c, _)| c.uncompressed_offset as usize);
        let mut out = Vec::with_capacity(len);
        if offset < first {
            out.extend_from_slice(&self.raw(offset, end.min(first))?);
        }
        while out.len() < len {
            let pos = offset + out.len();
            let missing = Error::UnexpectedEof { at: pos, wanted: end - pos, len: self.image_len() };
            let ci = self.chunk_at(pos).ok_or(missing.clone())?;
            let (block, rel) = self.block_at(ci, pos - self.chunks[ci].0.uncompressed_offset as usize)?;
            let rest = block.get(rel..).filter(|rest| !rest.is_empty()).ok_or(missing)?;
            out.extend_from_slice(&rest[..rest.len().min(len - out.len())]);
        }
        Ok(out)
    }

    /// The expanded block of chunk `ci` that holds its byte `pos`, and where in the block that is.
    fn block_at(&self, ci: usize, pos: usize) -> Result<(Arc<Vec<u8>>, usize)> {
        const RECENT: usize = 16;
        let blocks = self.blocks[ci].get_or_init(|| self.blocks_of(ci)).as_ref().map_err(Clone::clone)?;
        let bi = pos / blocks.size;
        let place = blocks.places.get(bi).ok_or_else(|| Error::Compression(format!("chunk {ci} has no byte {pos}")))?;
        let recent = || self.recent.lock().unwrap_or_else(|e| e.into_inner());
        {
            let mut recent = recent();
            if let Some(at) = recent.iter().position(|(which, _)| *which == (ci, bi)) {
                let hit = recent.remove(at);
                let block = hit.1.clone();
                recent.push(hit);
                return Ok((block, pos % blocks.size));
            }
        }
        let mut bytes = self.raw(place.offset, place.offset + place.stored)?;
        if self.obscured {
            bytes.to_mut().iter_mut().for_each(|b| *b ^= compression::OBSCURE_KEY);
        }
        let block = Arc::new(crate::lzo::decompress(&bytes, place.size)?);
        let mut recent = recent();
        if recent.len() >= RECENT {
            recent.remove(0);
        }
        recent.push(((ci, bi), block.clone()));
        Ok((block, pos % blocks.size))
    }

    /// Where the blocks of chunk `ci` lie: the layout `read_compressed_chunk` reads.
    fn blocks_of(&self, ci: usize) -> Result<Blocks> {
        const HEADER: usize = 16;
        let start = self.chunks[ci].0.compressed_offset.max(0) as usize;
        let header = self.raw(start, start + HEADER)?;
        let mut r = Reader::new(&header);
        let _tag = r.u32()?;
        let size = (r.u32()? as usize).max(1);
        let _compressed = r.u32()?;
        let count = (r.u32()? as usize).div_ceil(size);
        let sizes = self.raw(start + HEADER, start + HEADER + 8 * count)?;
        let mut r = Reader::new(&sizes);
        let mut offset = start + HEADER + 8 * count;
        let mut places = Vec::with_capacity(count);
        for _ in 0..count {
            let (stored, size) = (r.u32()? as usize, r.u32()? as usize);
            places.push(Block { offset, stored, size });
            offset += stored;
        }
        Ok(Blocks { size, places })
    }

    /// The package with each payload read when it is first looked at.
    pub fn into_package(mut self) -> Result<Package> {
        let mut pkg = std::mem::take(&mut self.tables);
        // What the tables were read from isn't looked at again.
        self.chunks.iter_mut().for_each(|(_, cell)| *cell = OnceLock::new());
        let place = |e: &ObjectExport| (e.serial_offset.max(0) as u32, e.serial_size.max(0) as u32);
        let header = pkg.summary.total_header_size.max(0) as usize;
        let end = pkg.exports.iter().map(|e| place(e).0 as usize + place(e).1 as usize).fold(header, usize::max);
        let total = self.image_len();
        if end < total {
            pkg.trailing = self.read_copy(end, total - end)?;
        }
        pkg.export_data = Payloads::on_demand(self, pkg.exports.iter().map(place));
        Ok(pkg)
    }

    /// Materialise the whole package (every payload decompressed).
    pub fn load(&self) -> Result<Package> {
        // Every chunk is needed: expand them all at once, over the cores.
        if self.chunks.len() > 1 {
            crate::package::par_map(self.chunks.len(), |i| {
                let _ = self.chunk_data(i);
            });
        }
        let mut pkg = self.tables.clone();
        let mut max_end = pkg.summary.total_header_size.max(0) as usize;
        for e in &pkg.exports {
            let start = e.serial_offset.max(0) as usize;
            let size = e.serial_size.max(0) as usize;
            pkg.export_data.push(self.read_range(start, size)?.into_owned());
            max_end = max_end.max(start + size);
        }
        let total = self.image_len();
        if max_end < total {
            pkg.trailing = self.read_range(max_end, total - max_end)?.into_owned();
        }
        Ok(pkg)
    }
}

/// The summary, from a prefix of the file that grows until it holds all of it.
fn read_summary(image: &Image) -> Result<Summary> {
    let mut size = 64 << 10;
    loop {
        let end = size.min(image.len());
        let prefix = image.get(0, end).ok_or(Error::UnexpectedEof { at: 0, wanted: end, len: image.len() })?;
        match Summary::read(&mut Reader::new(&prefix)) {
            Err(Error::UnexpectedEof { .. }) if end < image.len() => size *= 4,
            other => return other,
        }
    }
}
