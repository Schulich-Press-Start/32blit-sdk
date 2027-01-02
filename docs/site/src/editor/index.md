---
title: Editor manual
order: 0
summary: How to author 32blit scenes, maps, sprites, effects, UI, input bindings and 3D content in the desktop editor.
---

The 32blit editor is an optional desktop tool for authoring the data a game loads: scenes, tile maps, tilesets, sprites, effects, UI layouts, audio cues, input bindings and 3D meshes. Game builds read the same files whether or not you open the editor, so you can switch between the editor, a text editor and your own tools at any time.

This manual describes the Windows desktop editor built from `editor/` in the SDK. A browser build of the same editor exists for 2D authoring; the differences are listed in [Projects](projects.md#browser-editor).

## Start here

- [Interface overview](interface.md): the window layout, docks, menus and keyboard shortcuts.
- [Projects](projects.md): create or open a project and understand its files.

## Panels

| Panel | What it edits | Page |
| --- | --- | --- |
| Scene Viewport | 2D scenes and tile maps | [2D Scene Viewport](scene-viewport.md) |
| Entities, Prefabs | Objects in the active scene and their components | [Entities, prefabs and the inspector](entities.md) |
| Scene Viewport, Entities | Collision shapes and categories | [Set up collision](collision.md) |
| Layers | Map layers of the active scene | [2D Scene Viewport](scene-viewport.md#layers) |
| Scene Viewport (3D) | 3D scenes, lighting and materials | [3D scenes](three-d.md) and [Rooms, doors and distance meshes](rooms-portals.md) |
| Meshes | Imported models and their preview | [Meshes and model import](meshes-import.md) |
| Tilesets | Tile properties, tile animations and terrain sets | [Tilesets](tilesets.md) |
| Sprites | Sprite sheets and their clips | [Sprites and clips](sprites.md) |
| UI | Menus and screen layouts | [UI layouts](ui-layouts.md) |
| Audio | Sound cues | [Audio cues](audio.md) |
| VFX | 2D particle effects and their layers | [Effects and particles](vfx.md) |
| Input | Input bindings for named actions | [Input bindings](input.md) |
| Images, Fonts | PNGs and bitmap fonts, for viewing | [Fonts and images](fonts-images.md) |
| Project Files, Documents | Every file in the project, and plain text files | [Project Files and Documents](project-files.md) |
| Tools, Live | The log, the console and the values of a running game | [Logs, console and live editing](logs-and-console.md) |

## Running games

- [Play, preview and build](play-and-build.md): **Preview**, **Run** and **Live Run**, and what each one does.
- [Logs, console and live editing](logs-and-console.md): read the game log, send console commands and change live values.
- [Troubleshooting](troubleshooting.md): common problems and their fixes.

## Tutorials

- [Input actions without code](tutorials/input-actions.md): change a game's controls in the Input panel.
- [Make and place a particle effect](tutorials/particle-effect.md): build an effect in VFX and place it in a scene.
- [Import a model and set its lighting](tutorials/import-model.md): import a vertex-coloured model and compare the lighting modes.
- [Tilemaps and terrain](tutorials/tilemap-terrain.md) and [Top-down scene from scratch](tutorials/top-down-scene.md): build 2D maps and scenes.
