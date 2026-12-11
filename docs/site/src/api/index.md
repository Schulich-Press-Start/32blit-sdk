---
title: API reference
summary: Classes and functions a game can call, grouped by module.
---

Coming next: how the modules fit together (core engine, world, game scene, 3D renderer) and which header to include for each.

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
