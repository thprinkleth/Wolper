---
name: wolper-validate-change
description: Validate Wolper runtime, product, or packaging changes with the full Tempest packaging workflow.
---

# Validate a Wolper change

Run validation from the repository root. Packaging requires Windows x64,
MSVC, a Windows SDK, CMake, Rust (cargo), the Tempest CLI, an existing
signing key, and every product in place: the public submodules
(`git submodule update --init`) and the private clones beside them.

For code or packaging changes, run both release scripts without arguments,
one after the other:

```powershell
.\build-tempest.ps1
.\build-public-tempest.ps1
```

The first rebuilds every product as an internal build and packs, signs, and
verifies every `.tempest` mod, including the all-in-one, into `output/private`.
The second rebuilds the public products and packs them into `output/release`.
Do not replace them with `package-tempest.ps1`, a selected-product build,
direct `build.ps1` or CMake invocation, or `-SkipBuild`.
Documentation-only changes do not require rebuilding unless they change
packaging inputs.

The repository has no test suites. A temporary program or script that checks a
concern during development goes under `out/tests`, which Git ignores, and is
never committed or referenced from documentation.

Review failures, fix those caused by the change, and rerun affected checks.
If prerequisites are unavailable, report the missing tools and leave packaging
marked unverified. Never treat existing outputs as a successful rebuild.

Package integrity does not verify behavior in Paladins.
For lifecycle, hook, or ABI changes, check standalone and owner-plus-companion
behavior in the game when available. For menu changes, check rendering and input.
Report completed checks and outstanding in-game validation separately.
