# 32blit-sdk Agent Entry Guide

Quick router and rules for coding agents working in `32blit-sdk`. Read the matching runbook before editing a subsystem.

## Runbook Router

| Task area | Read first | Deep reference |
| --- | --- | --- |
| Blit3D / Pip3D renderer, shaders, physics, 3D perf | [docs/runbooks/three-d.md](docs/runbooks/three-d.md) | [docs/3DPerformance.md](docs/3DPerformance.md) |
| Editor (desktop/web), tilemaps, Tiled, particles/VFX, audio, FPS | [docs/runbooks/editor-sdk.md](docs/runbooks/editor-sdk.md) | [docs/SDKConventions.md](docs/SDKConventions.md), [editor/README.md](editor/README.md) |
| Linux port (`32blit-linux`), Miyoo/Onion OS, T113-S3 hardware | [docs/runbooks/hardware.md](docs/runbooks/hardware.md) | [32blit-linux/README.md](32blit-linux/README.md) |

## Subsystem Ownership Map

| Path | Owns |
| --- | --- |
| `32blit/` | Core engine, `Surface`, `Map` (BTMP v3), `ParticleEmitter`, `FrameRateCounter`, audio mixer |
| `32blit-sdl/` | Desktop/Emscripten SDL2 HAL, panel emulation, `--fps`, `--panel` |
| `32blit-linux/` | Native Linux HAL (DRM/KMS + `/dev/fb0`, `FramebufferWait`, evdev, `t113.toolchain`) |
| `libs/world/` | ECS `World`, `ComponentPool`, scene parser/writer, component metadata |
| `libs/game_scene/` | `GameScene`, `Scene3D`, `GameScene3D`, `MapCompositor`, `Vfx`, `AudioCues`, `UiScreen`, `ScreenUi`, OBJ import |
| `libs/three_d/` | Public C++17 `Blit3D` wrapper + private C++20 hash-pinned Pip3D/PipCore overlays |
| `editor/` | ImGui + SDL2 desktop editor (`32blit-editor`) and WebAssembly build (`32blit-editor-web`) |
| `tools/three-d-checks/` | Headless CI correctness + benchmark driver for 3D, `GameScene`, and `32blit-linux` |
| `tools/scene-player/` | Generic preview runtime (`Preview saved scene`) + `registry.json` exporter |
| `tools/blit-tools/` | One-way Tiled 1.12.2 importer (`blit import`), `Tiled.cmake`, `export_registry.cpp` |

## Non-Negotiable Conventions

- **C++17 public / C++20 private:** Public SDK headers and consumers stay C++17. Pip3D/PipCore headers, macros, and C++20 compilation remain strictly `PRIVATE` inside `libs/three_d/`. Ordinary 2D builds (`COMPONENTS Scene`) must never fetch or build Pip3D.
- **Student-facing C++:** In `examples/`, `templates/`, and docs, prefer **named functions over lambdas** and keep control flow plain and readable.
- **No trailing comments:** Put comments on their own line above the code, only when the intent is non-obvious.
- **Exact hash-pinning:** Never delete, bypass, or loosen SHA-256 assertions in `libs/three_d/Dependencies.cmake`, `libs/three_d/*498ceee4.cmake`, or `ci/prepare_examples.py` just to make a build pass.
- **STM32 float safety:** Core SDK and `Blit3D` compile with `-Wdouble-promotion`. Widen `float` to `double` explicitly and put double constants in named `constexpr double` values.
- **Fixed 10 ms simulation:** `update(uint32_t time)` runs at 10 ms fixed steps (`time` is a monotonic ms timestamp, not a delta). Never advance physics, motion, or effects in `render()`.
- **Transactional prep, zero hot-path allocs:** Validate, decode, and allocate before publishing a scene or resource. Never decode assets, open files, or allocate in `render()` or per-tick playback.
- **RGB565 channel layout:** SDK RGB565 has **red in the low 5 bits**. Never swap in a vendor BGR565 format without pixel-level color checks.
- **Windows GDI window capture:** Set `SDL_RENDER_DRIVER=software` when capturing SDL windows via GDI.
- **Scoped verification only:** Never run full-SDK or all-examples builds mid-flight. Build and run only the targeted test executable(s) listed in the relevant runbook.

## Do / Don't Checklist

| Do | Don't |
| --- | --- |
| Build game, editor, `tools/scene-player`, and `registry.json` from the same SDK revision | Hand-edit headers to patch around a stale kit or player |
| Attach custom `ComponentPool<T>` in `init()` before `game.open()` | Retain `world.get<T>()` pointers across removals or scene reloads |
| Use `Map::logical_to_world` / `world_to_logical` for projected maps | Feed projected pixel coordinates into axis-aligned tile collision |
| Keep vendor checkouts unmodified; stage changes in versioned overlays | Edit downloaded Pip3D/PipCore checkouts in place |
| Report exact scope (offscreen bench vs completed presentations vs LCD scanout) | Claim 60 FPS, T113 speed, or thermal stability from short/unverified runs |

## Public Repo Hygiene

Never commit or paste into tracked repo files (`AGENTS.md`, `docs/`, code, tests, CI artifacts):
- Local workstation paths (e.g. `C:/Users/...`, `/home/...`)
- IP addresses, hostnames, credentials, passwords, tokens, or SSH keys
- ROM-derived game names, screenshots, assets, or private game sources
- Proprietary vendor headers, shared libraries, or helper binaries (e.g. MI GFX)
