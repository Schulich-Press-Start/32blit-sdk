---
title: Project layout
order: 30
summary: The files in a game project, what each one is for, and where the built game finds them.
---

A project is a folder with `blit-project.json` at its root. Every path inside the project's files is relative to that root and uses `/`, whatever folder the file referring to it is in.

## A new project

```text
My Game/
  blit-project.json     the manifest: startup scene, build settings, render settings
  game.cpp              your game code
  CMakeLists.txt        builds the "game" target
  CMakePresets.json     the windows, windows-mingw and linux presets
  registry.json         the components the editor offers
  scenes/
    main.scene          the startup scene (empty in a 2D project)
  assets/               art, sound and data files (a 3D project starts with a floor)
  .gitignore            ignores build folders and the editor layout file
```

The packaged editor kit also copies a `Runtime/` folder with a prebuilt generic player for **Preview**.

## A project with content

Garden Walk (`examples/garden-walk` in the SDK) shows the usual files once a project has content:

```text
assets/
  gardener.png              a sprite sheet
  gardener.sprite.json      its frame grid and named clips
  garden.png                tile art
  garden.tileset.json       tile size, tile properties such as "solid", animations
  input.bindings            named input actions
  menu.audio.json           audio cue IDs and their WAV files
  pause.ui.json             a screen layout (menu)
  vfx/fountain-pop.vfx.json a visual effect
  font/garden.font          a packed 32blit font
scenes/
  main.scene                entities and their components
  main.map                  the tile map for main.scene (same base name)
  main.map.json             the map's tileset, solid overrides and connections
  shed.scene, shed.map, shed.map.json
  connected/meadow.scene    a neighbouring map, joined at an edge
```

| File | Holds | Read by |
| --- | --- | --- |
| `blit-project.json` | Startup scene, registry path, collision category names, sprite preloads, platform build settings, `render_fps`, `motion_interpolation`, `scene3d`, `render3d`, `frame_mode`, `mipmaps` | `GameScene::open()`, the editor |
| `.scene` | Entities, prefabs and their component values, as text | `GameScene` |
| `.map` and `.map.json` | Tile layers (binary BTMP), and a sidecar with the tileset, solidity overrides and edge connections | `GameScene` |
| `.tileset.json` | Tile image, tile size, property names and the tiles that have them, animations | `GameScene` |
| `.sprite.json` | Sprite sheet image, frame size and named clips with frame times | `GameScene` (through `Sprite.asset`) |
| `.vfx.json` | One effect: sprite layers, particle emitters and timed audio cues | `Vfx`, `ParticleEmitter2D`, `Vfx2D` |
| `.audio.json` | Cue IDs mapped to WAV files | `AudioCues` |
| `.ui.json` | A screen layout: canvas size, widgets, text, focus order | `UiScreen`, `ScreenUi` |
| `.bindings` | Named actions with fallback buttons, keys and controller buttons | `InputActions` |
| `.font` | A packed 32blit font | `FontAsset`, `.ui.json` layouts |
| `CREDITS.txt` | Optional: your credits for art and sound made by others. See [Sharing your game](sharing.md#credit-your-art-and-sounds) | The build, which adds it to `LICENSES.txt` |
| `registry.json` | Component names and field types | The editor only |

A scene uses the map with its own base name (`main.scene` uses `main.map`). A scene can name another map instead with a second line `# blit-map scenes/other.map`.

## Names in components

Components refer to files with short project-relative paths:

- `Sprite.asset` is the sprite descriptor path without `.sprite.json`, for example `assets/gardener`.
- `Door.scene`, `ScreenUi.asset`, `Vfx2D.asset` and `ParticleEmitter2D.asset` are full project-relative paths, for example `scenes/shed.scene`.

Path fields hold up to 63 bytes of UTF-8. They may not start with `/`, contain `.` or `..` parts, backslashes, colons or control characters. Name and clip fields hold up to 23 bytes.

## The built game

Building the `game` target copies `blit-project.json`, `registry.json`, the whole `assets/`, `scenes/` and `generated/` folders, and asset files with known extensions (images, WAVs, scenes, maps and descriptors) from other folders into `data/` next to the executable.

At startup the game picks its data folder like this:

1. If the working folder contains `blit-project.json` and the executable lives somewhere inside that folder, it reads the project itself. This is how the editor starts your game with **Run**, **Live Run** and **Play**, and how `.\build-windows\Debug\game.exe` behaves when you start it from the project folder.
2. Otherwise it reads `data/` next to the executable. A shared game uses this copy, so rebuild after changing a scene or an asset before you share it.

Build folders (`build-windows`, `build-mingw`, `build-linux` and any folder starting with `build-`) are never copied. Keep your own scratch files out of `assets/` and `scenes/`, because everything in those folders ships with the game.
