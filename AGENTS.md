# 32blit-sdk agent guide

A short router for coding agents. Work through the checklist before writing any code, and meet the definition of done before you say a task is finished.

**Start omp from the repository root.** These instructions, `.omp/RULES.md`, the skills in `.omp/skills/` and the path rules in `.agents/rules/` load only when the working directory is inside this repo. Task subagents never see this file; they get `.omp/RULES.md`.

## Before you write code

1. **Find the shared building block.** Look it up in [docs/runbooks/editor-building-blocks.md](docs/runbooks/editor-building-blocks.md) (editor) or [docs/runbooks/sdk-modules.md](docs/runbooks/sdk-modules.md) (SDK). Use it, or extend it for every caller. Never write a second copy next to it.
2. **Read the runbook** for the area (router below), and the skill if one matches the task.
3. **Find the test** that covers the code: `python tools/agent_check.py <file>` prints it. If no test covers it, plan the focused test you will add (skill `add-focused-test`).
4. **Read the whole function or file you will change.** Edit only the lines that change; don't rewrite a whole existing file. Keep the file's line endings.

## Definition of done

- [ ] What the user asked for works, seen in the program you just built (a running editor for UI, a test or a run for SDK code). Not an older binary, and not a different editor window.
- [ ] A focused test covers each behaviour you changed or fixed, and it fails without your change.
- [ ] The tests `agent_check` lists for your files pass. Name them, and their results, in your reply.
- [ ] New or changed public declarations have a `/// @brief` comment above them, and docs and runbooks match the new behaviour.
- [ ] `python tools/agent_check.py <your files>` shows no errors, and every warning is fixed or explained. After committing, also run `python tools/agent_check.py --commit HEAD`.
- [ ] You report what you didn't verify. "Builds" and "an unrelated test passes" are not "works".

## Mistakes agents have made here, and the rule for each

| What went wrong before | Rule |
|---|---|
| Widgets and helpers re-implemented 3-9 times (save, path checks, create dialogs, splits, numeric boxes) | Use the building-blocks index; extend the shared helper instead of copying it |
| A shared control was changed for one panel and broke the others (sliders removed everywhere, row heights, filter width) | Change shared controls only with the `change-shared-editor-control` skill; check every call site |
| Values staged behind an Apply button, so Ctrl+Z did nothing until save | Every edit commits as one undo step through the document's history (`push_history`, `ScenePreview::edit`) |
| "Done" claimed while the change wasn't in the build the user ran; an unrelated test used as proof | Follow the definition of done; verify in the binary you just built |
| 852 lines of `scene.cpp` lost when a CRLF rewrite went into a commit | Edit, don't rewrite whole files; `agent_check` warns about content loss and mixed line endings |
| Behaviour changed with no test; tests with no asserts or ones that can't fail | Add one focused test per behaviour (skill `add-focused-test`) |
| Public headers without doc comments | `/// @brief` above every public declaration (skill `add-sdk-api`) |
| Comments after code; lambdas in examples | Comments go on their own line above; examples, templates and docs use named functions |
| `registry.json` patched by hand and left stale | Regenerate it with the project's `blit_component_metadata` target (skill `add-component-field`) |
| Magic numbers copied (10 ms, 240 fps, 20 undo steps) | Use the named constant (`blit::update_interval_ms`, `blit::max_render_rate`, `history_limit`) |
| Allocation or file access in per-frame code | Prepare at load; prove it with an allocation-guard test |
| Local paths committed in generated files | No workstation paths, IPs or credentials in tracked files (`agent_check` errors) |
| Another agent's lines committed with yours | Commit only your own hunks; check only your own paths |

## Router

| Task | Read first | Skill |
|---|---|---|
| Editor panel, tab, dialog or control | [editor-sdk.md](docs/runbooks/editor-sdk.md), [editor-building-blocks.md](docs/runbooks/editor-building-blocks.md) | `add-editor-panel`, `change-shared-editor-control` |
| Component field (struct, scene, inspector) | [editor-sdk.md](docs/runbooks/editor-sdk.md) | `add-component-field` |
| SDK feature for games (`libs/`, `32blit/engine`) | [sdk-modules.md](docs/runbooks/sdk-modules.md), [SDKConventions.md](docs/SDKConventions.md) | `add-sdk-api` |
| Any test | the area's runbook, section 5 | `add-focused-test` |
| Blit3D / Pip3D renderer, shaders, 3D performance | [three-d.md](docs/runbooks/three-d.md), [3DPerformance.md](docs/3DPerformance.md) | |
| Linux port, Miyoo / Onion OS, T113-S3 | [hardware.md](docs/runbooks/hardware.md), [32blit-linux/README.md](32blit-linux/README.md) | |
| Tilemaps, Tiled import, particles, audio | [editor-sdk.md](docs/runbooks/editor-sdk.md), [NativeTilemaps.md](docs/NativeTilemaps.md) | |

## Who owns what

| Path | Owns |
|---|---|
| `32blit/` | Core engine, `Surface`, `Map`, `ParticleEmitter`, `FrameRateCounter`, audio, input helpers, `blit::log` |
| `32blit-sdl/`, `32blit-linux/` | Desktop/Emscripten SDL2 HAL; native Linux HAL (DRM/KMS, fbdev, evdev) |
| `libs/world/` | ECS `World`, components and `SDK_COMPONENT`, scene parser and writer, grid, collision, input actions |
| `libs/game_scene/` | `GameScene`, 3D scenes, UI, VFX, audio cues, saves, dialogue, model import |
| `libs/three_d/` | Public C++17 `Blit3D` + private C++20 hash-pinned Pip3D overlays |
| `editor/` | ImGui + SDL2 editor (`32blit-editor`, `32blit-editor-web`) and its `Editor.*` tests |
| `examples/`, `templates/` | Student-facing games; plain code, named functions |
| `tools/` | `agent_check.py`, `three-d-checks`, `scene-player`, `blit-tools` (Tiled import, registry exporter) |

## Non-negotiable conventions

- **C++17 public / C++20 private.** Pip3D/PipCore stay `PRIVATE` inside `libs/three_d/`. 2D builds never fetch Pip3D.
- **Student-facing code** (`examples/`, `templates/`, docs snippets): named functions, no lambdas, plain control flow.
- **No trailing comments.** A comment goes on its own line above the code, and only when the intent isn't obvious.
- **Hash pins.** Never delete, bypass or loosen the SHA-256 checks in `libs/three_d/Dependencies.cmake`, `libs/three_d/*498ceee4.cmake` or `ci/prepare_examples.py`.
- **STM32 float safety.** `-Wdouble-promotion` is on: widen explicitly and name double constants.
- **Fixed 10 ms simulation.** `update(time)` gets a timestamp, not a delta. Nothing advances in `render()`.
- **Transactional prep, zero hot-path allocation.** Validate, decode and allocate before publishing; never in `render()` or per tick.
- **RGB565 has red in the low 5 bits.**
- **Windows GDI capture** needs `SDL_RENDER_DRIVER=software`.
- **Scoped verification only.** No full-SDK or all-example builds; run the tests `agent_check` prints.
- **One SDK revision.** Build the game, editor, `tools/scene-player` and `registry.json` from the same checkout. Never hand-patch headers to match a stale kit.
- **World handles.** Attach a custom `ComponentPool<T>` in `init()` before `game.open()`. Never keep `world.get<T>()` pointers across removals or reloads.
- **Projected maps.** Convert with `Map::logical_to_world` / `world_to_logical`; never feed projected pixels to tile collision.
- **Vendor code.** Keep downloaded Pip3D/PipCore checkouts unmodified; changes go in versioned overlays.
- **Performance claims.** State the exact scope (offscreen bench, completed presents, LCD scanout). Never claim 60 FPS, T113 speed or thermal stability from short runs.

## Public repo hygiene

Never put these in tracked files (code, docs, tests, assets, generated `.import.json`):
- workstation paths (`C:/Users/...`, `/home/...`), IP addresses, hostnames, credentials, tokens or keys;
- ROM-derived names, screenshots, assets or sources;
- proprietary vendor headers, libraries or helper binaries.

## Commits

Other agents edit this tree at the same time. Commit only the hunks you wrote, with one clear subject. Check them with `python tools/agent_check.py --commit HEAD` afterwards.
