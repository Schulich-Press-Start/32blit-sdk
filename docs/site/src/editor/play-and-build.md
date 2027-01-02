---
title: Play, preview and build
order: 150
group: Running games
summary: Run a project from the editor with Preview, Run, Live Run or Play, and pause, step and stop the running game.
---

The editor runs games as separate programs in their own window. The launch commands sit on the menu bar, to the right of the **Game** menu. Which ones appear depends on the project's `blit-project.json` (see [Projects](projects.md#blit-projectjson)).

<!-- shot: editor/play/menu-bar-launch.png | the menu bar with Preview, Run, Live Run and the status "Disconnected" after the Game menu; a project made with File > New Project in the packaged kit (it has a preview player), no game running -->

| Command | Appears when | What it does |
| --- | --- | --- |
| **Preview** | The platform has `preview_exe`, or `render3d` is set | Starts the generic scene player on the selected saved scene. Nothing is compiled. |
| **Run** | The manifest has `target` and the platform has `preset`, `build_dir` and `exe` | Builds what changed in your C++ game, then runs it. |
| **Live Run** | Same as **Run** | Builds and runs your game, then rebuilds and reloads it while you work. |
| **Play** | The platform has `play_exe` | Runs an already packaged game without building. |
| **Stop** | Any of the commands above appears | Ends the running game, build or Live Run and disconnects. Shown while one is running. |

Only one game, build or Live Run runs at a time. The menu bar shows only what you can use: while something runs, **Stop** (and **Restart Preview** during a preview) replaces the start commands. When the editor is attached to a game you started yourself, **Disconnect** is shown instead.

## Saving before a start

**Preview**, **Restart Preview**, **Run** and **Live Run** save all your changes first, like **File > Save All**, and then start. You can still undo afterwards.

If a file cannot be saved, nothing starts. A window lists each such file with the reason, and **Show** opens it. The other files are saved, and no edits are lost. The usual reasons are:

- **The file changed on disk** since you opened it. The editor never overwrites it. Keep a copy of your edits, then use **File > Revert**, or close and reopen a document tab.
- **A value was rejected.** Correct it or click **Discard edits** in the inspector.
- **A 3D component is unfinished**, so the scene would not load. Give it what it needs or remove it. To run the scene as it is, use **File > Save Scene** first.

**Play** runs a finished package, so it does not save.

<!-- shot: editor/play/unsaved-files.png | the Unsaved files window naming one file and the reason; a copy of examples/garden-walk with a scene file made read-only and edited, then Run -->

## Status

The text at the right of the menu bar shows what is happening: **Configuring...**, **Compiling 3 of 12: game.cpp**, **Linking...**, **Copying project data...**, **Playing (fresh game)** after a build, **Playing (already built)** when nothing had to be built, **Starting Live Run...**, **Live Run is on**, **Connected to** the game's title, **Paused** or **Running**, or a failure such as **Build failed (code 1)**. A failure is shown in orange and opens the log at the first error; click the text to open the log again. Hover it for the project name and the full status.

Build output and everything the game prints appear in **Tools > Build / Game Log**; see [Logs and console](logs-and-console.md).

## Preview

**Preview** starts the project's generic scene player and opens the selected scene: the scene in the active viewport tab, or the project's startup scene when a map or nothing is selected. Hover the command to see which scene it will open.

The generic player is a prebuilt program that plays scenes using only the SDK's built-in components (sprites, maps, effects, UI, 3D meshes, lights and physics). It does not run your game's own C++, so custom components and game rules do nothing in the preview. Use **Run** for those.

While the preview runs, the command becomes **Restart Preview**. Click it to save your changes and restart the player on the same scene.

When `render3d` is set, the preview needs the generic player built for that resolution, listed under the platform's `preview_profiles`. If it is missing, the command's tooltip and the status explain what to install.

The editor connects to the preview automatically, so **Game > Pause**, **Step 10 ms** and the **Live** panel work.

## Run

**Run** runs these steps, showing their output in the log:

1. `cmake --preset <preset> -B <build_dir>`
2. `cmake --build <build_dir> --config Debug --target <target>`, compiling several files at a time.
3. Runs `exe` from the project folder, with a debug bridge so the editor can connect.

**Run** makes a Debug build, so that you can stop at breakpoints in your code and look at variables. With Visual Studio, the SDK's drawing, physics and scene code is optimized in it, so a 3D game keeps its speed. Your own code runs more slowly than in a [Release build](../start/building.md#release-builds).

The game starts as its code decides; a scene game opens the manifest's startup scene. If any step fails, the status names the exit code and the log shows the compiler or CMake errors. A failed build does not start an older executable.

A project with 3D scenes must be a 3D game. If it is not, **Run** offers to turn 3D on first; see [Run a 3D scene](three-d.md#run-a-3d-scene).

The first build compiles the SDK as well as your game and takes a minute or more. After that, the editor leaves out the steps that have nothing to do:

| You changed | What runs |
| --- | --- |
| Nothing | The game starts at once. |
| Scenes, maps, images, sounds or other data | The data is copied beside the game. Nothing is compiled. |
| `game.cpp` or another source or header of your game | The files that use it are compiled and the game is linked. |
| `CMakeLists.txt`, the SDK or a build output | CMake and the compiler check everything and build what is out of date. |
| A preset, or which C++ files the project has | The project is configured first, then built. |

With a preset that uses Ninja or Makefiles, and in projects that add their own custom targets with `add_custom_target`, step 2 always runs; only the configure step is left out.

To make the third row faster in an older project, add `PRECOMPILED_HEADERS` to its `blit_scene_game` line; see [Building](../start/building.md).

To configure anyway, choose **File > Reconfigure**. To build everything from scratch, stop the game and delete the build folder. To change how many files are compiled at once, set the `CMAKE_BUILD_PARALLEL_LEVEL` environment variable before you start the editor; the default is the number of processors.

When `render3d` is set, the game window's emulated panel matches the 3D resolution.

## Live Run

**Live Run** configures the project if needed and starts the SDK's `blit dev` command, which builds and runs the game and then keeps watching:

- When you save a C++ source file, it rebuilds the game and restarts it. The registered World state is saved before the restart and restored after `init()`, so the game continues from where it was. A failed build leaves the running game alone.
- When you save the startup scene, its map, the map's `.map.json` or its tileset, it reloads the scene in the running game without rebuilding. Add other files to watch with `scene_watch` in `blit-project.json`.

The status shows **Starting Live Run...** until the game connects, then **Live Run is on**. **Stop** ends both the watcher and the game. Live Run needs Python 3.9 or newer on the `PATH` and the SDK folder. It runs the SDK's own tools, so there is nothing else to install.

## Play

**Play** runs the packaged game at the platform's `play_exe` without building it. The editor does not connect to it, so **Live** and the console are not available.

## Pause, step and stop

While the editor is connected to a game, the **Game** menu controls it:

| Item | Action |
| --- | --- |
| **Refresh entities** (<kbd>F5</kbd>) | Reloads the entity list in **Live**. |
| **Pause** | Pauses the game's updates. |
| **Step 10 ms** | While paused, advances the game by one 10 ms update. |
| **Resume** | Continues after a pause. |
| **Disconnect** | Disconnects the editor; the game keeps running. |

<!-- shot: editor/play/game-menu.png | the Game menu open while a game is connected and paused, Stop on the menu bar; examples/garden-walk started with Run, then Game > Pause -->

**Stop** on the menu bar ends the game. Changes made in a running game, including **Live** edits, are never written back to your scene files.

## Settings that apply at launch

**File > Project Rendering** sets the 3D resolution, the render target and motion interpolation. A running game keeps the settings it started with: stop and start it again to apply new ones. See [Project Rendering](projects.md#project-rendering).
