# Tempest game-file reader

`Cargo.toml`, `Cargo.lock` and `crates/` are a copy of `Tempest.UnrealScript` from
[LowRezStudio/Tempest](https://github.com/LowRezStudio/Tempest) at commit `c583af0a`. Its crates declare the MIT
license in `Cargo.toml`. `crates/tempest-assets/data/LICENSE-ww2ogg` covers the Vorbis codebooks beside it.

Wolper links `tempest-assets` into the DLLs that read the game's files through `runtime/src/Game/upk` (a static
library) and `runtime/src/Game/UpkTool.*`, so it needs no `upk.exe`.

Changes to Tempest's code:

- `crates/tempest-upk/src/image.rs` (new), used by `file.rs` and `tfc.rs`: package and texture-cache files are read
  by range with `pread` under emscripten (the browser viewer), whose `mmap` would copy whole files of up to 1.36 GB
  into memory. Windows still maps them. `Tfc::raw` returns a `Cow`, so `tempest-assets/src/texcache.rs` borrows it.
- `crates/tempest-upk/src/share.rs` (new): a host can hold the readers to so many threads and so many bytes in each
  cache of packages. Everything that spread over all processors, and the two caches, keep to it.
- `crates/tempest-upk/src/payloads.rs` (new): a package opened with `PackageFile::into_package` reads each export's
  payload from its file when it is first looked at. The class database, the shared material packages and the server's
  editors open theirs that way, and the caches count the bytes held instead of the file sizes. `Package` builds its
  name lookup on its first `find_name`, and its tables are sized up front.
- `crates/tempest-upk/src/file.rs`: where a compressed chunk's blocks lie is read once, not for each block taken.
- `crates/tempest-unrealscript/src/context.rs`: `load_files_parallel` leaves the exports of one class unparsed, for
  the class database the shader caches, which it dropped after parsing them, and one package's exports are parsed on
  every core too.
- `crates/tempest-assets/src/mcts/workspace.rs`: opening the tables reads the assembly alone. The English texts are
  read when they are first asked for, the other languages never.
- `crates/tempest-assets/src/mcts/create.rs`: `usages` writes out the names of a path only for a match.
- `crates/tempest-assets/src/texture_ops.rs`: a texture's preview reads only the mip it shows.
- `crates/tempest-assets/src/pathindex.rs`: a package's search index is made straight from its tables, without the
  three million paths it stands for.
- `crates/tempest-assets/src/json.rs`: `object` makes a JSON object without copying what goes into it. `json!` copies
  each value, so a nested answer was copied once for every level.
- `crates/tempest-assets/Cargo.toml`: no mimalloc under emscripten, which links its own.

The rest are in `crates/tempest-assets/src/serve.rs`:

- `Server::call_read_bin` answers only the 24 reading methods Wolper calls. Wolper calls nothing else, so the
  linker leaves out the other 150-odd methods and the editing code behind them (about 10 MB per DLL).
- The servers of one process share what opening a folder reads (`Opened`): the classes, the search index and the
  tables, each made on every core. A second server opens at once.
- `particle.system` takes `lods`, how many of each emitter's levels of detail to read: all of them make its answers
  3.6 times as large, and some callers need only one. It also takes `lod`, the first level to read, held to each
  emitter's last, and `shareLevels`: a level made of the same modules as the one before it comes without them.
- The class defaults `particle.system` completes a module with are merged member by member up the class chain. A class
  that stores only part of a distribution, as spheres and cylinders do of their `StartLocation` and every `_Seeded`
  module does, lost its parent's `Op` and `LookupTableChunkSize`: such a table read as one number for all three axes.
- An `exact` `workspace.search` whose path names an object of another class answers nothing instead of scanning
  every package. Callers trying one material class after another spent seconds on those scans in a replay load.
- A script package is decompiled ahead only for `package.open` itself, not for each reading method that opens one.
- `object.extract` answers with the payload instead of writing it to a file.

To update the copy, replace these files with the same ones from a newer Tempest checkout and apply these changes
again. Then update the commit above and run `cargo build` once in `runtime/src/Game/upk`, so its `Cargo.lock`
picks up any dependency changes (the CMake build passes `--locked`).
