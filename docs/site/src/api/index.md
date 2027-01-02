---
title: API reference
summary: Classes and functions a game can call, grouped by module.
---

The SDK has two layers. The **engine** (namespace `blit`) opens the screen and gives you drawing, input, sound and files. The **libraries** (namespace `sdk`) add what the editor saves: entities, scenes, effects, menus and 3D. Each library builds on the ones before it, and you only link what you use.

| You are making | Include | Link in CMake |
| --- | --- | --- |
| A game from scenes made in the editor | `game_scene.hpp` | `blit_scene_game(game SOURCES game.cpp)` |
| The same with 3D scenes | `game_scene.hpp` and `scene_3d_game.hpp` | `blit_scene_game(game THREE_D SOURCES game.cpp)` |
| A game that draws everything itself | `32blit.hpp` | `blit_executable(game game.cpp)` |
| The same with the 3D renderer | `32blit.hpp` and `three_d.hpp` | `target_link_libraries(game Blit3D)` as well |

`game_scene.hpp` includes `32blit.hpp` and the World headers, so most scene games need no other include. Some helpers have a header of their own, such as `door_tracker.hpp`; each page names it.

If you are new to the SDK, read [Getting started](../start/getting-started.md) first and come back here to look things up.

## Modules

| Module | Contents |
| --- | --- |
| [Engine](engine.md) | Game loop entry points, time, timers, tweens, buttons and pointer input, files, saves, logging and frame timing. |
| [Particles](particles.md) | `ParticleEmitter` and `ParticleConfig` for 2D particle effects. |
| [Graphics](graphics.md) | `Surface`, `Pen`, drawing, sprites, fonts, blending and tile maps. |
| [Audio](audio.md) | Audio channels, waveforms, ADSR envelopes and streamed WAV and MP3 playback. |
| [Math and types](types.md) | `Point`, `Rect`, `Size`, `Vec2`, `Vec3`, matrices and geometry helpers. |
| [World and scenes](world.md) | `World`, entities, components, the registry, the scene format, collision, grids, doors, tile properties and input actions. |
| [Game scene](game_scene.md) | `GameScene`, `Scene3D`, project assets, VFX, audio cues, dialogue, UI screens, the 2D camera and saved progress. |
| [3D renderer](three_d.md) | `Renderer3D`, meshes, materials, textures, lighting, billboards and 3D physics. |
| [Debug bridge](bridge.md) | Connecting a running game to the editor for live inspection. |
