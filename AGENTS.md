# Wolper repository guide

Wolper is a Windows x64 C++20 in-process overlay for the game's Direct3D 11
and Direct3D 9 renderers. The repository uses one shared runtime and
independently selectable product source trees.

## Code design

Prefer code that is easy to understand on the first read.

- Implement current requirements with straightforward control flow.
- Use descriptive names, cohesive functions, and clear ownership.
- Prefer guard clauses when they reduce nesting.
- Add abstractions only when they simplify existing code or share behavior
  that belongs together. Avoid speculative flexibility and trivial wrappers.
- Reuse existing facilities. Keep changes focused on the request.
- Use RAII for owned resources. Preserve required lifetime, synchronization,
  validation, and failure checks.
- Prefer clearer code before adding comments. Keep comments brief and limited
  to non-obvious reasons, constraints, and contracts. Preserve legal notices.
- Remove obsolete code and stale comments caused by the change.
- Follow `format/.clang-format`; preserve include order. CI checks the tree
  with clang-format 23.1.2 (`format/format.ps1 -Check`).

## Feature cost

Every new feature runs inside the game's frame, so:

- Keep its cost as low as possible: work out what can be worked out once
  instead of per frame, and keep heavy work off the game and presentation
  threads.
- Give it an on/off setting in its product's settings, on by default.
- While it is off it costs nothing: no hooks installed, no per-frame work,
  reads, or allocations beyond checking the setting.

## Source layout

`runtime/` is the only build source root:

- `runtime/src` owns initialization, host-game discovery, shared hooks, the
  ImGui overlay, input, settings, state, and the generic product-extension API.
- `runtime/products/<product>` is its own repository: a Git submodule for a
  public product, a clone that this repository ignores for a private one. Every
  folder under `runtime/products` that has a `CMakeLists.txt` is a product; one
  that is not there is simply absent.
- `runtime/products/<product>/src` owns one product implementation.
- `runtime/products/<product>/CMakeLists.txt` is that product's source manifest.
  Its `wolper_add_product()` call declares the product's version, bit, menu tab, package
  archive, all-in-one membership, public-release membership (`PUBLIC`), and the
  private folder its public release contains (`PRIVATE_PART`). The
  manifest of a retired product returns first unless the product is selected by
  name, which keeps it out of every release.
- `runtime/products/<product>/package` contains that product's package metadata.
- Product-only assets and generator scripts stay in the product repository
  (`assets`, `tools`). Shared SDK and third-party content lives under
  `runtime/SDK` and `runtime/ext`; shared generator scripts live under `tools`.
- `runtime/products/allinone` holds only the all-in-one package metadata, in a
  private repository; the all-in-one is packed only when it is there.

A change to a product is committed in that product's repository first; for a
public product, the new submodule commit is then committed here.

Do not copy a product implementation into another product. Shared fixes belong
in `runtime/src`; product behavior belongs in exactly one product directory.
Generated SDK files and third-party content must not be edited unless the task
explicitly requires it.

## Build and package composition

The root `CMakeLists.txt` includes `runtime/CMakeLists.txt`, which discovers the
product folders, validates the `WOLPER_PRODUCT` selection, and owns
`wolper_add_product()` and every product target. It also writes
`bin/wolper-packages.txt`, the package list that both package scripts read. For code or packaging changes, run both release scripts from the repository
root without arguments, one after the other:

```powershell
.\build-tempest.ps1
.\build-public-tempest.ps1
```

`build-tempest.ps1` builds every product as an internal build
(`WOLPER_INTERNAL_BUILD`) and packs, signs, and verifies every `.tempest` mod,
including `allinone`, into `output/private`. `build-public-tempest.ps1` builds
the products whose manifest passes `PUBLIC` and packs them into
`output/release`. Both need every product and private part in place: the public
submodules and the private clones. Each product manifest decides what an internal build enables
for it; shared files never name the products. Do not substitute
`package-tempest.ps1`, a selected-product build, `build.ps1`, a direct CMake
build, or `-SkipBuild` for this validation.
Use [the validation skill](.agents/skills/wolper-validate-change/SKILL.md) for
prerequisites and reporting. Documentation-only changes do not require
rebuilding unless they change packaging inputs.

`release-tempest.ps1 <product>` releases a new version of one or more public products: it checks them and pushes a
`<product>-v<version>` tag for each. Run it only when asked to release. The tag makes CI build the product from public
code, sign it, and upload it to the mod website, where it goes live. A product whose manifest names a `PRIVATE_PART`
would lack that part: the script builds and uploads it itself, which needs the private part and the signing key, and CI
signs its own package but only keeps it with the run. Whichever uploads the package also attaches it to a GitHub release
of the tag. The release notes are the `## <version>` section of the product's `CHANGELOG.md`. A first version also needs
`SUMMARY.txt` beside it, one line about the mod of at most 140 characters.

The `web` preset (emscripten, `EMSDK` set; `cmake --preset web` then `cmake --build --preset web`) builds the
browser viewers a product manifest declares with `wolper_add_web_viewer()` into `out/build/web/bin/web/<output>`,
from `runtime/cmake/WolperWeb.cmake`; shared browser code lives in `runtime/src/Web`. It does not replace the
release scripts for validating Windows changes.

The repository contains no test suites. Temporary test programs or scripts
written during development go under `out/tests`, which Git ignores; never add
them to `runtime/src`, a product folder, or a `tests` folder in the sources, and
do not reference them from documentation.

Build outputs are written to `out/build/all/bin`, or `out/build/<product>/bin`
for a single product. Product targets all use
the same shared runtime. The `all` preset builds only the standalone product
DLLs; there is no combined `Wolper.dll` target. Exactly one loaded module owns
the Present hook, ImGui context, and WndProc chain; companion modules are
discovered through `ProductExtensionApi`.

## Runtime and extension rules

`runtime/src/Runtime/ModuleEntry.cpp` owns deferred module initialization.
`runtime/src/Runtime/ProductExtension.*` owns extension discovery and dispatch.
`runtime/src/Runtime/ProductRuntimeContext.*` provides generic lifecycle services
without knowing a product. Shared extension settings composition lives under
`runtime/src/Settings`. Each product owns its extension provider and composition
source.
Shared hooks must remain product-neutral and route optional behavior through the
extension dispatcher.

Treat changes to `ProductExtensionApi` as ABI changes: update its version,
header-size checks, every producer, every consumer, and owner-plus-companion
behavior together. Do not pass ownership of STL objects or module-local
allocations across the API. Keep `DllMain` lightweight and preserve deferred
initialization.

## Source sharing

The tree is shared as source. Keep machine paths and includes that reach outside
the repository out of it, and never commit signing keys or other secrets.

Products are discovered from their folders. Build files, presets, scripts, CI,
and shared code must not list or name individual products (`.gitmodules` is
the one list, of public products only), so removing a product folder that no
other product depends on leaves configure, build, and packaging working.
Guidance that applies to one product belongs in that product's repository.

This repository and the public products never name a private product or
repository. A private product is cloned into `runtime/products/<product>`,
which `.gitignore` ignores unless it is a submodule here, so add a new public
product with `git submodule add -f`. A public product can keep a part private
the same way, as a clone in a folder its own `.gitignore` names, as long as the
product builds without it; its manifest includes the part only when the folder
is there.

## Interface design

Use `runtime/src/Overlay/OverlayMenuTheme.*` tokens and
`runtime/src/Overlay/UiWidgets.*` for all menus. Before changing any shared or
product menu, read [the UI rules](docs/overlay-ui.md).

## State and settings

Shared menu and interface state is in `runtime/src/State/OverlayState.*`.
Product state lives in its product `src` tree, and each product registers a
provider with `Settings::RegisterProduct` (`runtime/src/Settings/Settings.*`)
that owns its settings serialization. The settings service merges those fields
into the product's JSON file and keeps the interface settings in `shared.json`.

## Commits

Every repository uses one-line [Conventional Commits](https://www.conventionalcommits.org):
`type(scope): what changed`, for example `fix(replay): keep the camera outside shut gates`.

- Types: `feat`, `fix`, `perf`, `refactor`, `docs`, `build`, `ci`, `chore`.
- The scope is the part that changed (`replay`, `hud`, `settings`). Leave it out when a change has no single part.
- At most 72 characters, imperative, lower case, no full stop.
- One commit holds one change. If the line needs an "and", it is probably two commits.
- Add a body only for a reason the diff can't show, in three short lines at most. Test results, measurements and
  what is still unchecked belong in the report, not in the commit.
- A submodule update takes the product as its scope: `chore(matchledger): update for the new death screen`.

## Completion

Review the diff for regressions and unnecessary complexity. Report what changed,
which checks passed, and any unavailable validation. Package verification does
not prove live hook, input, rendering, or companion-loading behavior; report
in-game checks separately.
