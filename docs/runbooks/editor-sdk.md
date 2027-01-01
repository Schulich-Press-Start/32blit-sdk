# Editor & Scene SDK Runbook

Read this before touching `editor/`, `libs/game_scene/`, `libs/world/`, `tools/blit-tools/`, `tools/scene-player/`, or `32blit/engine/{particle,fps}.*`. Before you write a widget or helper, look it up in [editor-building-blocks.md](editor-building-blocks.md) (editor) or [sdk-modules.md](sdk-modules.md) (SDK). Deep references: [docs/SDKConventions.md](../SDKConventions.md), [editor/README.md](../../editor/README.md), [docs/NativeTilemaps.md](../NativeTilemaps.md), [docs/TiledCompatibility.md](../TiledCompatibility.md), [docs/Particles.md](../Particles.md).

## 1. Editor Architecture (Desktop vs Browser)

| Feature | Desktop (`32blit-editor`) | Browser (`32blit-editor-web`) |
| --- | --- | --- |
| Toolchain | Native C++17 + SDL2 + ImGui docking | Emscripten (`emcmake`) + WebAssembly + `miniz` |
| 2D scenes, maps, sprites, UI, Audio, VFX | Yes | Yes (shared `MapCompositor`, `NativeMapData`, `ParticleEmitter`) |
| 3D viewport, gizmos, `BlitScene3D`, model import (OBJ/glTF/FBX) | Yes | **No** — never advertise or wire native 3D/model import in web |
| Raw Tiled import (`blit_tools.py`) | Yes (invokes host Python CLI) | **No** — convert on host, then Import Project ZIP |
| `Build & Run`, `Preview saved scene`, `Dev`, Live | Yes | **No** — ZIP import/export only (in-memory working copy) |

- **Preview vs Build & Run:** **Preview saved scene** runs the generic player (`tools/scene-player`, built-in 2D/3D components only, saved files only). **Build & Run** compiles and runs the project's C++ (`game.cpp`). Both save every edit first through `DocumentCommandTable::save_then_run`; a file that cannot be saved stops the start.
- **Partial builds:** `BuildState` (`editor/build_state.hpp`) decides what **Build & Run** can leave out, from the files MSBuild's tracking logs say the last successful build read. It needs `<build_dir>/blit-stage-<target>-Debug.cmake`, which `blit_scene_game()` writes only when every custom target in the project is marked `BLIT_TRACKED_INPUTS`. Mark a new SDK custom target only if it runs solely because of files in its `DEPENDS`; otherwise projects using it must be built in full. `python ci/check_incremental_build.py <project> --preset windows --build-dir build-windows` checks that a second build compiles nothing.
- **Windows GDI captures:** Set `SDL_RENDER_DRIVER=software` when taking GDI window screenshots of the editor or SDL player.

## 2. Native Tilemaps (BTMP v3) & Tiled 1.12.2 Intake

- **BTMP v3 model (`docs/NativeTilemaps.md`):** `blit::TileRef` is **32-bit one-based** (`0` = empty). Independent logical cell width/height; 5 projections (orthogonal, isometric, staggered, hexagonal, oblique); sparse signed chunks; 13 native blend modes; sparse `BTP2` tile props.
- **Logical vs projected coordinates:** `Transform2D`, `BoxCollider2D`, `move_against_tiles`, and `GridNavigation` stay in **logical pixels**. Projection is presentation only—use `Map::logical_to_world` / `world_to_logical` and `Map::cell_at`.
- **Single converter:** Both CLI (`blit import <map.tmj|tmx> --project-dir <dir>`) and desktop editor invoke `tools/blit-tools/blit_tools.py`. Never parse TMX/TMJ at runtime.
- **Importer ownership:** Generated outputs live in `generated/<stem>.generated.{scene,map,map.json,map.props}` and are hash-tracked by `.generated.import.json`. Never overwrite edited or unowned generated files. Author custom entities in a separate root `.scene` that includes the generated `.scene`.
- **Imageless defined tiles:** Valid nonvisual content—retain refs/properties/timing, draw nothing, emit diagnostic. Never fabricate a red missing-image marker as game artwork. Undefined refs and missing declared image files remain errors.
- **Text/SVG baking:** Optional host Tiled `tmxrasterizer`; text bakes require `--acknowledge-local-fonts` and visual inspection. `.map.json` `asset_files` lists project-relative payloads staged into `data/` on build.

## 3. Particles, VFX, Audio Cues & FPS Runtime

| Subsystem | Key contract |
| --- | --- |
| **Particles (`32blit/engine/particle.hpp`)** | `blit::ParticleEmitter` is bounded, contiguous, zero-alloc after `prepare()`/`reserve()`. Legacy heap `ParticleGenerator` is removed. Run `python ci/prepare_examples.py <examples-dir>` before building external `32blit-examples` (strict SHA-256 check). |
| **VFX & scene emitters (`libs/game_scene/vfx.hpp`)** | Single `.vfx.json` format for `sdk::Vfx`, `Vfx2D`, and `ParticleEmitter2D`. `game.update(time)` advances them and holds their clock while paused; check its `effects_error`. Custom loops call `game.update_effects(time)` and `game.reset_effects_clock(time)` themselves. Configure `set_effect_limits()` before `open()`. |
| **Audio cues (`libs/game_scene/audio_cues.hpp`)** | `.audio.json` preloads WAVs as 22050 Hz signed mono PCM (native accepts PCM8/PCM16LE mono/stereo, 8000–192000 Hz, 16 MiB cap) on one shared cue voice. Native backends **must** call `sdk::AudioCues::set_native_output_available(true/false)` around output open/close. |
| **Render FPS HUD (`32blit/engine/fps.hpp`)** | `--fps` flag (SDL & Linux) or `blit::FrameRateCounter` + `blit::draw_fps`. Pass **actual monotonic ms** (never paused/stepped sim time). Measures completed game renders over ≥1 s windows; restores surface pen, clip, alpha, and mask. |
| **ScreenUi & Scene lifecycle** | Attach custom `ComponentPool<T>` in `init()` before `game.open()`. Never retain `world.get<T>()` pointers across reloads. Call `game.update(time)` first in `update()`, skip world input when it reports `consumed` or `paused`, and call `game.draw_ui()` last in `render()`. |

## 4. Common Traps

- **Revision mismatch:** Always build the game, `32blit-editor`, `tools/scene-player`, and `registry.json` (`blit_component_metadata`) from the **same SDK checkout revision**. Never hand-add missing declarations to match a stale kit.
- **Stale `registry.json`:** After adding or changing `SDK_COMPONENT` fields, build the project's `blit_component_metadata` target and copy the generated `registry.json` over the tracked one. Never hand-edit it. The editor back-fills SDK built-ins and their fields, never a game's own components. `tools/agent_check.py` compares every tracked registry with the sources.
- **Built-in components:** A component declared in namespace `sdk` is a built-in (`ComponentInfo::builtin`). Its `SDK_COMPONENT` line is the only list: `read_scene_metadata` in `editor/scene_metadata.hpp` back-fills every registered built-in, so there is no editor list to update.
- **Undo model:** Every edit commits as one undo step (Enter, focus loss, drag release). Never stage values behind an Apply button. A new document type must be wired into the Save/Undo/Redo dispatch in `editor/editor_commands.cpp`; see [editor-building-blocks.md](editor-building-blocks.md#undo-redo-and-dirty-state-the-document-model).
- **Numeric box vs slider:** The numeric box (`numeric_edit`) is the default for values. `slider_field` is only for live scrubbing (zoom, timeline). Change one field at a time, at the user's request.
- **Asset paths:** All authored paths in `.scene`, `.sprite.json`, `.tileset.json`, `.map.json`, `.ui.json`, `.audio.json`, and `.vfx.json` are **project-relative** (max 63 UTF-8 bytes for `path_field_size`, `/` separators, no `..`).
- **Dynamic RGBA layer clearing:** `Surface::clear()` uses source-over blending; zero-alpha pen does **not** erase old pixels. Zero pixel storage explicitly before repainting an RGBA layer.

## 5. Scoped Verification Commands

**First, always:** `python tools/agent_check.py <files you changed>`. It runs the cheap checks and prints the exact build and ctest commands for the tests that cover those files. Run those, not the whole suite.

**Editor native tests (Windows PowerShell; drop `-DSDL2_DIR` on Linux):**
```powershell
cmake -S editor -B build/editor-tests "-DSDL2_DIR=$PWD/vs/sdl/SDL2-2.28.5/cmake" -DBLIT_EDITOR_TESTS=ON
cmake --build build/editor-tests --config Release --target map_edit_test tile_tools_test tile_preview_test
ctest --test-dir build/editor-tests -C Release -R 'Editor\.(MapEditing|TileTools|TilePreviewPixels)' --output-on-failure
```
All editor tests are named `Editor.<Name>`: run them with `ctest --test-dir build/editor-tests -C Release -R '^Editor\.'`, and list the names with `ctest -N -R '^Editor\.'`.

**Browser editor build (with Emscripten activated):**
```sh
emcmake cmake -S editor -B build/editor-web -DCMAKE_BUILD_TYPE=Release
cmake --build build/editor-web --target 32blit-editor-web
```

**GameScene / native assets / particles / audio tests (via `tools/three-d-checks`):**
```sh
cmake --build build/three-d-release --target native_assets_test particle_vfx_test native_audio_cues_test --parallel 2
ctest --test-dir build/three-d-release \
  -R 'GameScene\.(NativeAssets|GeneratedData|ParticleVfx|NativeAudioCues)' \
  --output-on-failure --no-tests=error
```

**FPS HUD & frame status tests (`-DBLIT_WORLD_TESTS=ON` in an SDL build):**
```sh
cmake --build build/sdk-sdl --config Release --target blit_fps_tests blit_render_timing_tests blit_frame_status_tests blit_frame_rate_sdl_tests
ctest --test-dir build/sdk-sdl -C Release -R 'Engine\.(FrameRateCounter|RenderTiming)|Simulator\.(FrameStatus|FrameRateHUD)' --output-on-failure
```
*(Note: `Simulator.FrameRateHUD` opens a real SDL window and requires a graphical desktop.)*

**Tiled importer Python tests:**
```sh
python -m pytest tools/blit-tools/tests/test_blit_tiled.py
```
