//! The export payloads of a [`crate::Package`]. Those of a package opened with [`crate::PackageFile::into_package`]
//! are read from its file when they are first looked at: a reader wants a few of the tens of thousands a package
//! holds, and expanding all of them costs a hundred megabytes and as many milliseconds.

use std::borrow::Cow;
use std::ops::{Index, IndexMut};
use std::sync::atomic::{AtomicUsize, Ordering};
use std::sync::{Arc, OnceLock};

use crate::file::PackageFile;

#[derive(Clone, Default)]
struct Payload {
    /// Where it lies in the source's uncompressed image, while `bytes` is unset.
    offset: u32,
    size: u32,
    bytes: OnceLock<Vec<u8>>,
}

#[derive(Clone, Default)]
pub struct Payloads {
    items: Vec<Payload>,
    source: Option<Arc<Source>>,
}

struct Source {
    file: PackageFile,
    /// The bytes of the payloads read from it so far.
    read: AtomicUsize,
}

impl Payloads {
    /// Payloads at these places (offset, size) of a package file.
    pub(crate) fn on_demand(file: PackageFile, places: impl Iterator<Item = (u32, u32)>) -> Payloads {
        let items = places.map(|(offset, size)| Payload { offset, size, bytes: OnceLock::new() }).collect();
        Payloads { items, source: Some(Arc::new(Source { file, read: AtomicUsize::new(0) })) }
    }

    /// One that can't be read is empty, as the payload of an export without data is.
    fn read<'a>(&self, item: &'a Payload) -> &'a Vec<u8> {
        item.bytes.get_or_init(|| {
            let bytes = self.from_file(item);
            if let Some(source) = &self.source {
                source.read.fetch_add(bytes.len(), Ordering::Relaxed);
            }
            bytes
        })
    }

    fn from_file(&self, item: &Payload) -> Vec<u8> {
        self.source.as_ref().and_then(|source| source.file.read_copy(item.offset as usize, item.size as usize).ok()).unwrap_or_default()
    }

    /// A payload for one look: read from the file again the next time, unless it is held already.
    pub fn once(&self, i: usize) -> Cow<'_, [u8]> {
        let item = &self.items[i];
        match item.bytes.get() {
            Some(bytes) => Cow::Borrowed(bytes),
            None => Cow::Owned(self.from_file(item)),
        }
    }

    pub fn len(&self) -> usize {
        self.items.len()
    }

    pub fn is_empty(&self) -> bool {
        self.items.is_empty()
    }

    pub fn get(&self, i: usize) -> Option<&Vec<u8>> {
        self.items.get(i).map(|item| self.read(item))
    }

    pub fn first(&self) -> Option<&Vec<u8>> {
        self.get(0)
    }

    pub fn iter(&self) -> impl Iterator<Item = &Vec<u8>> {
        self.items.iter().map(|item| self.read(item))
    }

    pub fn push(&mut self, bytes: Vec<u8>) {
        self.items.push(Payload { offset: 0, size: 0, bytes: OnceLock::from(bytes) });
    }

    pub fn extend(&mut self, payloads: impl IntoIterator<Item = Vec<u8>>) {
        payloads.into_iter().for_each(|bytes| self.push(bytes));
    }

    pub fn clear(&mut self) {
        *self = Payloads::default();
    }

    /// Takes out the payloads from `at` on.
    pub fn split_off(&mut self, at: usize) -> Vec<Vec<u8>> {
        let taken = (at..self.len()).map(|i| std::mem::take(&mut self[i])).collect();
        self.items.truncate(at);
        taken
    }

    /// About how much memory they take now.
    pub fn held(&self) -> usize {
        self.items.len() * std::mem::size_of::<Payload>() + self.source.as_ref().map_or(0, |source| source.read.load(Ordering::Relaxed))
    }
}

impl Index<usize> for Payloads {
    type Output = Vec<u8>;

    fn index(&self, i: usize) -> &Vec<u8> {
        self.read(&self.items[i])
    }
}

impl IndexMut<usize> for Payloads {
    fn index_mut(&mut self, i: usize) -> &mut Vec<u8> {
        self.read(&self.items[i]);
        self.items[i].bytes.get_mut().expect("read above")
    }
}

impl From<Vec<Vec<u8>>> for Payloads {
    fn from(payloads: Vec<Vec<u8>>) -> Payloads {
        let mut all = Payloads::default();
        all.extend(payloads);
        all
    }
}

impl std::fmt::Debug for Payloads {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        write!(f, "{} payloads", self.len())
    }
}
