//! A file's bytes, read by range: memory-mapped natively, read with `pread`
//! under emscripten, whose `mmap` copies the whole file into linear memory
//! (the texture caches run to 1.36 GB).

use std::borrow::Cow;
use std::fs::File;

pub struct Image {
    #[cfg(not(target_os = "emscripten"))]
    map: memmap2::Mmap,
    #[cfg(target_os = "emscripten")]
    file: File,
    #[cfg(target_os = "emscripten")]
    len: usize,
}

impl Image {
    pub fn open(file: File) -> std::io::Result<Image> {
        #[cfg(not(target_os = "emscripten"))]
        {
            // SAFETY: read-only mapping of a file nothing writes through this handle.
            let map = unsafe { memmap2::Mmap::map(&file)? };
            Ok(Image { map })
        }
        #[cfg(target_os = "emscripten")]
        {
            let len = file.metadata()?.len() as usize;
            Ok(Image { file, len })
        }
    }

    pub fn len(&self) -> usize {
        #[cfg(not(target_os = "emscripten"))]
        return self.map.len();
        #[cfg(target_os = "emscripten")]
        return self.len;
    }

    pub fn is_empty(&self) -> bool {
        self.len() == 0
    }

    /// Bytes `start..end`, `None` past the end.
    pub fn get(&self, start: usize, end: usize) -> Option<Cow<'_, [u8]>> {
        if start > end || end > self.len() {
            return None;
        }
        #[cfg(not(target_os = "emscripten"))]
        return Some(Cow::Borrowed(&self.map[start..end]));
        #[cfg(target_os = "emscripten")]
        {
            use std::os::unix::fs::FileExt;
            let mut bytes = vec![0; end - start];
            self.file.read_exact_at(&mut bytes, start as u64).ok()?;
            Some(Cow::Owned(bytes))
        }
    }
}
