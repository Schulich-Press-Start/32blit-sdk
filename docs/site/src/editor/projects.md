---
title: Projects
order: 20
summary: Create or open a project, what each project file is for, the blit-project.json fields and the Project Rendering settings.
---

A project is a folder with a `blit-project.json` file at its root. The editor opens one project at a time. Every path the editor shows is relative to the project root and uses `/`.

## Create a project

On Windows:

1. Choose **File > New Project...**.
2. Choose **3D** or **2D**. Nothing is chosen for you, and **Create** stays grey until you choose. You can change it later with **File > 3D Game**, and a 3D game can have [2D scenes too](../start/mixed-scenes.md).
3. Enter a **Name**. Use 1 to 80 letters, digits, spaces, hyphens or underscores. The name becomes the folder name and the CMake project name.
4. **Path** is the folder that the project folder goes into. Type another one, or click **Browse for folder...**. It must exist, and you must be able to write in it.
5. Click **Create**. The editor creates a new child folder with the project name and opens it. It refuses to use a folder that already exists, so it never overwrites a project.

![The New Project dialog](../images/editor/new-project-dialog.png)

The new project contains:

| Path | Purpose |
| --- | --- |
| `blit-project.json` | The project manifest (see below). |
| `scenes/main.scene` | The startup scene. It is empty in a 2D project. In a 3D project it has a floor, a camera and a sun, so **Run** shows something at once. |
| `assets/` | A folder for your art, sound and data. A 3D project starts with the floor's mesh and texture in it. |
| `registry.json` | The list of built-in components and their fields, so scenes can use them before the first build. |
| `game.cpp`, `CMakeLists.txt`, `CMakePresets.json` | The source of a generic scene game. You can run the project without editing them. |
| `.gitignore` | Ignores build folders, `CMakeUserPresets.json` and the editor layout file. |
| `Runtime/` | Only in the packaged editor kit: a prebuilt generic player, so **Preview** works without a compiler. |

The project is ready for 2D scenes. To run a 3D scene from it, change one line of `CMakeLists.txt` first; see [Run a 3D scene](three-d.md#run-a-3d-scene).

The source files come from `Editor/SceneStarter/` in the packaged editor kit. A development build of the editor without `SceneStarter` uses `templates/scene-game` from the SDK instead, and the new project has no `Runtime/` folder. In that case use **Run** to try the project.

## Change the startup scene

The startup scene is the one the game opens first. Choose it in **File > Startup Scene**, or right-click a scene's tab and choose **Use as startup scene**. The choice is saved at once, and the next **Run** uses it. When the project has more than one scene, the tab of the startup scene says **(startup)**.

## Turn 3D on or off

**File > 3D Game** has a check mark when the game is built with 3D scenes. Choose it to change that. The next **Run** sets the build up again; you do not need to delete the build folder or edit `CMakeLists.txt`.

The editor also offers to turn 3D on when you add the first 3D component to a scene of a 2D project, and when **Run** would build a game that cannot load its 3D scenes. The item is grey when the project's own `CMakeLists.txt` decides.

## Open a project

Choose **File > Open Project...** and select the folder that contains `blit-project.json`, or start the editor with `--project <folder>`:

```text
32blit-editor.exe --project C:\Games\garden-walk
```

**New Project...** and **Open Project...** are disabled while a game is running or connected. Stop the game and disconnect first. With unsaved files, the editor asks before it closes the project. See [Close the editor](interface.md#close-the-editor). Only open projects you trust: **Run** and **Live Run** run the project's own build scripts.

Command line options:

| Option | Meaning |
| --- | --- |
| `--project <folder>` | Open this project at startup. |
| `--connect <host:port>` | Without `--project`, attach to a running game at this bridge address. With `--project`, it sets the address used for the project's own Debug game. |
| `--viewport-res <size>` | Choose the 3D viewport resolution at startup: `160x120`, `320x240`, `480x272`, `640x480` or `auto`. See [Viewport resolution](#viewport-resolution). |
| `--help` | Print the options. |

## blit-project.json

The manifest is a JSON object. Only `scene` is required. Paths are project-relative.

```json
{
  "name": "Garden Walk",
  "target": "game",
  "scene": "scenes/main.scene",
  "registry": "registry.json",
  "collision_categories": ["Default", "Door"],
  "windows": {
    "preset": "windows",
    "build_dir": "build-windows",
    "exe": "build-windows/Debug/game.exe"
  },
  "linux": {
    "preset": "linux",
    "build_dir": "build-linux",
    "exe": "build-linux/game"
  }
}
```

| Field | Meaning |
| --- | --- |
| `name` | The project name written by **New Project**. The editor itself shows the folder name. |
| `scene` | The startup scene that **Play**, **Run** and the generic player load first. Written by **File > Startup Scene**. |
| `scene3d` | `true` to build the game with 3D scenes, `false` for a 2D game. Written by **New Project** and **File > 3D Game**. Without it, the `BLIT_SCENE_3D` option of the project's CMake decides. |
| `registry` | The component registry the editor uses to list components and fields. Without it, the editor looks for `registry.json` in the platform's `build_dir`. |
| `target` | The CMake target that **Run** and **Live Run** build. |
| `windows`, `linux` | Settings for each host platform (see the next table). The editor reads the one for the platform it runs on. |
| `collision_categories` | Up to 32 names for the `category` numbers of `BoxCollider2D` and `Collider3D`, in number order. Written by **File > Collision Categories...**. See [Collision categories](entities.md#collision-categories). |
| `scene_watch` | Extra paths that **Live Run** watches for changes, such as sprite descriptors the game loads itself. |
| `sprite_preloads` | An object that maps a `.scene` path to an array of sprite stems. The player loads these sprites with the scene, for sprites that game code assigns at runtime. |
| `render3d` | The 3D resolution as `{"width": 320, "height": 240}`, with an optional `"guard_band": 16` or `32`, written by **Project Rendering > 3D Resolution** and **Guard band**, and an optional `"output_scale": 2` for a 160x120 or 320x240 size, written by **Sharp text and HUD (2x)**, which [doubles the game's screen](../start/resolution.md#output-scale) around the 3D picture. |
| `render_fps` | Render target from 1 to 240 frames per second. Default 60. |
| `motion_interpolation` | `true` to interpolate drawing between fixed updates. Default `false`. |
| `frame_mode` | How a 3D game makes its frames: `"overlap"`, `"always"` or `"adaptive"`. Without it every frame is drawn directly. Written by **Project Rendering > 3D Frame Mode**. |
| `mipmaps` | `true` to draw distant textures from [smaller copies](../start/3d-materials.md#mipmaps), `false` not to. Without it the game's code decides, and the default is off. Written by **Project Rendering > Smooth distant textures (mipmaps)**. |

Platform fields:

| Field | Meaning |
| --- | --- |
| `preset` | CMake configure preset used by **Run**, **Live Run** and **Reconfigure**. |
| `build_dir` | Build folder for that preset. |
| `exe` | The executable that **Run** starts after building. |
| `play_exe` | A packaged game that **Play** starts without building. |
| `preview_exe` | The generic player that **Preview** starts. |
| `preview_profiles` | Generic players for each 3D resolution, for example `{"320x240": "Runtime/profiles/320x240/game.exe"}`. Used when `render3d` is set. |

Edit the manifest in **Documents** (open it from **Project Files**). Reopen the project after changing paths so the editor reads them again.

## Project Rendering

**File > Project Rendering** saves rendering settings into `blit-project.json`. The menu is available only when everything is saved and no game is running or connected.

<!-- shot: editor/menu-project-rendering.png | File > Project Rendering open with the 3D Resolution submenu, Guard band, Sharp text and HUD (2x), the FPS box and Motion interpolation; examples/cold-circuit, everything saved, no game running -->

- **3D Resolution** chooses **Build default**, 160x120, 320x240, 480x272 or 640x480. The choice is saved immediately as `render3d`. The next **Run** or **Live Run** reconfigures the game at that size, and **Preview** starts the matching generic player from `preview_profiles`. The 3D views in the editor also render at this size unless you override it with **View > Viewport resolution**. Changing the size keeps the guard band; **Build default** removes it with `render3d`.
- **Guard band** chooses **Off**, **16 columns** or **32 columns**, available once a 3D resolution is chosen. The choice is saved immediately as `render3d.guard_band`, and the next **Run** or **Live Run** renders that many extra columns on each side of the game screen (and three quarters as many rows), for [3D reprojection](../start/3d-reprojection.md#the-guard-band). It applies to desktop and Linux builds only: the project's 32blit and web builds ignore it with a CMake warning. The screen, **Preview** and the editor's own 3D views keep the chosen resolution. See [Guard band](../start/resolution.md#guard-band) for the sizes.
- **3D Frame Mode** chooses how a 3D game makes its frames: **Off** (the default), **Overlap**, **Always** or **Adaptive**. The choice is saved immediately as `frame_mode`, and the next start uses it. Keep **Off** until the game is too slow on the device you build it for. [Choose a mode](../start/3d-reprojection.md#choose-a-mode-without-code) explains what each one costs.
- **Smooth distant textures (mipmaps)** stops fine textures, such as bricks and tiles, from flickering far away. It makes the game a little slower. The choice is saved immediately as `mipmaps` and wins over the game's code. The editor's 3D views show it at once, and the next start of the game uses it. See [Mipmaps](../start/3d-materials.md#mipmaps).
- **Sharp text and HUD (2x)** draws the game's text and HUD at twice the 3D resolution, available at 160x120 and 320x240. The choice is saved immediately as `render3d.output_scale`, and the next **Run** or **Live Run** builds it and opens a panel of the doubled size. Fonts and HUD art need a larger version to look sharper, and the HUD must be laid out from the screen size. Changing to a resolution that supports it keeps the choice. **Preview** still draws at the 3D resolution, enlarged. See [Output scale](../start/resolution.md#output-scale) for what it costs.
- **Render target (FPS)** takes a whole number from 1 to 240. **Motion interpolation** turns on interpolation between fixed updates. Click **Save Rendering** to write both. The simulation always runs at 100 Hz, and the target is a limit, not a guarantee of device speed.

Restart the game or the preview to apply new settings. They do not change a game that is already running. With **Live Run** on, the menu is grey. If you edit `blit-project.json` yourself then, Live Run restarts the game, and the new settings apply.

## Viewport resolution

**View > Viewport resolution** chooses the size at which the editor renders its 3D views, for the current session only:

- **Auto** follows **File > Project Rendering > 3D Resolution**. A project without a 3D resolution renders at 160x120.
- **160x120**, **320x240**, **480x272** or **640x480** apply at once to every open 3D view, which prepares its scene again at the new size.

The game frame guide and the screen UI overlay show the size being rendered. The setting is not saved in the project and does not change the game's resolution. To choose it at startup, pass `--viewport-res 640x480` (or `--viewport-res auto`) on the command line.

## Browser editor

The same editor can be built for the browser with Emscripten (see `editor/README.md` in the SDK). The browser editor authors 2D scenes, maps, tilesets, sprites, UI layouts, audio cues, input bindings and effects. It does not render or edit 3D scenes, import models or Tiled maps, run CMake, or launch or attach to games.

- **New Project** creates a project with `blit-project.json`, a built-in `registry.json` and `scenes/main.scene`, without game source.
- **Import Project ZIP** opens a project. Put `blit-project.json` at the root of the archive or in one enclosing folder, and include the registry and every asset the scenes use.
- **File > Save All**, then **Export Project ZIP**, downloads the project. The working copy lives in browser memory: reloading the page loses it, and saving does not change the ZIP you imported. The browser asks before you leave the page while a project is open.
