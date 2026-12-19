// Stamps the library with a hash of the reader's sources and locked dependencies (`READER_STAMP`), so answers
// kept from another reader are left behind.

use std::path::{Path, PathBuf};

fn collect(folder: &Path, files: &mut Vec<PathBuf>) {
    let Ok(entries) = std::fs::read_dir(folder) else { return };
    for entry in entries.flatten() {
        let path = entry.path();
        if path.is_dir() {
            collect(&path, files);
        } else {
            files.push(path);
        }
    }
}

fn main() {
    let manifest = PathBuf::from(std::env::var_os("CARGO_MANIFEST_DIR").expect("cargo sets CARGO_MANIFEST_DIR"));
    let sources = manifest.join("../../../ext/tempest/crates");
    println!("cargo:rerun-if-changed={}", sources.display());
    println!("cargo:rerun-if-changed=Cargo.lock");

    let mut files = vec![manifest.join("Cargo.lock")];
    collect(&sources, &mut files);
    files.sort();
    let mut hash: u64 = 0xcbf2_9ce4_8422_2325;
    for file in &files {
        let name = file.strip_prefix(&manifest).unwrap_or(file).to_string_lossy().replace('\\', "/");
        let contents = std::fs::read(file).unwrap_or_default();
        for byte in name.bytes().chain(contents) {
            hash = (hash ^ u64::from(byte)).wrapping_mul(0x100_0000_01b3);
        }
    }
    let out = PathBuf::from(std::env::var_os("OUT_DIR").expect("cargo sets OUT_DIR"));
    std::fs::write(out.join("stamp.rs"), format!("const READER_STAMP: u64 = {hash:#018x};\n")).expect("OUT_DIR is writable");
}
