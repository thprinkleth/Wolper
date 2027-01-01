# Wolper

Wolper is an x64 Direct3D 11 and Direct3D 9 overlay for Paladins, maintained by Shiro. This
repository holds the shared runtime, the build and packaging scripts, and one
Git submodule per public product under `runtime/products`.

Repository architecture and coding-agent guidance are documented in
[`AGENTS.md`](AGENTS.md).

## Products

Each product is its own repository, at `runtime/products/<product>`. Clone with
`--recurse-submodules` to get them with this one.

| Product | Repository | Output | Contents |
| --- | --- | --- | --- |
| Clips | [Wolper-Clips](https://github.com/thprinkleth/Wolper-Clips) | `WolperClips.dll` | Video clips of kills, deaths and the last seconds |
| Crosshair | [Wolper-Crosshair](https://github.com/thprinkleth/Wolper-Crosshair) | `WolperCrosshair.dll` | Crosshair and its designer |
| Loadouts | [Wolper-Loadouts](https://github.com/thprinkleth/Wolper-Loadouts) | `WolperLoadouts.dll` | Card loadouts stored in Wolper, copied to and from your account |
| Match Ledger | [Wolper-MatchLedger](https://github.com/thprinkleth/Wolper-MatchLedger) | `WolperMatchLedger.dll` | Match statistics, saved history, replay and play of the game |
| Performance | [Wolper-Performance](https://github.com/thprinkleth/Wolper-Performance) | `WolperPerformance.dll` | FPS and frametime panel, Boost settings for higher FPS, and match records |
| Replay | [Wolper-Replay](https://github.com/thprinkleth/Wolper-Replay) | `WolperReplay.dll` | Client-side demo recording, playback and live sharing; no longer maintained or released |
| Scoreboard | [Wolper-Scoreboard](https://github.com/thprinkleth/Wolper-Scoreboard) | `WolperScoreboard.dll` | Scoreboard and its configuration |

Match Ledger's cheat check and Loadouts' player lookup are private and not part
of these repositories; both products run without them.

## Source layout

`runtime/src` contains the shared initialization, hook, overlay, settings, and
product-extension runtime. Each product owns its implementation under
`runtime/products/<product>/src`; its package metadata, product-only assets and
generator scripts live in the same repository. Every folder under
`runtime/products` that has a `CMakeLists.txt` is a product; CMake and the build
and package scripts discover products from those folders. `tools` holds the
generator scripts for shared data, such as the card and item catalogue.

The **Keybinds** page shows every key of every product on a drawn keyboard and
changes them. Binds accept keyboard keys and mouse buttons, alone or with Ctrl,
Alt, and Shift, and named XInput controller buttons, including the D-pad,
bumpers, stick clicks, and triggers.

The shared menu supports controller navigation: use the D-pad or left stick to
move, A to select or edit, and B to cancel or close the menu. Sliders and the
custom Wolper switches, tiles, color swatches, navigation rail, and keybind
buttons all participate in the same ImGui navigation model.

## Multi-module use

The standalone DLLs cooperate automatically:

- Inject only `WolperScoreboard.dll`: Left Alt opens the scoreboard UI only.
- Inject only `WolperCrosshair.dll`: Left Alt opens the crosshair UI only.
- Inject both: the first DLL becomes the single DXGI/ImGui hook owner and detects
  the inactive companion. Left Alt opens one window containing every detected
  product's settings page.

The same composition works with every product DLL in any combination. This
keeps one `Present` hook, one ImGui context, and one WndProc chain while still
allowing each product to work independently. There is no combined runtime DLL;
load whichever standalone product DLLs you want to use together.

## Settings

Each DLL keeps its product-specific settings in one file under
`%APPDATA%\Wolper`, named by `SETTINGS_FILE` in the product's `CMakeLists.txt`,
such as `crosshair.json`.

Shared interface settings such as the menu key, accent, scale, and sounds are
stored in `%APPDATA%\Wolper\shared.json`. Every DLL reads that file, but only the
active overlay owner writes it, so injection order cannot change the menu's
appearance or controls. The settings `schemaVersion` is stored only in this
shared file. Each product's settings provider merges its fields into that
product's unversioned file.

Controller binds are persisted in the same `keybinds` object as keyboard and
mouse binds; older settings files remain compatible.

## Safety

Initialization is handed off from `DllMain` to a worker thread, rendering stays on
the game's render thread, and the overlay preserves the host render targets around
ImGui drawing. With D3D9 the overlay releases its default-pool resources before
every device reset, so fullscreen changes and lost devices recover normally. Loading any game modification may violate the game's terms; use
only where you have permission and accept the risk.

## License

Pull requests are welcome: [`LICENSE`](LICENSE) lets you fork, change, build and
test the code to contribute, without asking first. Any other use, including
releasing your own version, needs the author's permission. Code by others under
`runtime/ext` keeps its own license.
