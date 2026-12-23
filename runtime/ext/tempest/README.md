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

The rest are in `crates/tempest-assets/src/serve.rs`:

- `Server::call_read_bin` answers only the 24 reading methods Wolper calls. Wolper calls nothing else, so the
  linker leaves out the other 150-odd methods and the editing code behind them (about 10 MB per DLL).
- `particle.system` takes `lods`, how many of each emitter's levels of detail to read. Wolper draws only one,
  and the others made its answers 3.6 times as large. It also takes `lod`, the first level to read, held to each
  emitter's last: Wolper reads the level the player's particle detail (`ParticleLODBias`) gives.
- The class defaults `particle.system` completes a module with are merged member by member up the class chain. A class
  that stores only part of a distribution, as spheres and cylinders do of their `StartLocation` and every `_Seeded`
  module does, lost its parent's `Op` and `LookupTableChunkSize`: such a table read as one number for all three axes.
- An `exact` `workspace.search` whose path names an object of another class answers nothing instead of scanning
  every package. Callers trying one material class after another spent seconds on those scans in a replay load.

To update the copy, replace these files with the same ones from a newer Tempest checkout and apply these changes
again. Then update the commit above and run `cargo build` once in `runtime/src/Game/upk`, so its `Cargo.lock`
picks up any dependency changes (the CMake build passes `--locked`).
