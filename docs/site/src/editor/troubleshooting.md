---
title: Troubleshooting
order: 170
group: Running games
summary: Fixes for common problems with launching games, builds, connections, effects, input bindings, 3D views and model import.
---

Each entry starts with what you see, then explains the cause and the fix. Many problems also show a message in the status at the right of the menu bar (hover it for the full text) or in **Tools > Build / Game Log**.

## Launching and building

**Preview, Run and Live Run are gone from the menu bar.**
They are hidden while a game or build is running or the editor is connected: click **Stop** or **Disconnect** first.

**A launch command is missing from the menu bar.**
The commands depend on `blit-project.json`. **Run** and **Live Run** need `target` and the platform's `preset`, `build_dir` and `exe`. **Preview** needs `preview_exe` (or `render3d` with `preview_profiles`). **Play** needs `play_exe`. Edit the manifest and reopen the project. See [Projects](projects.md#blit-projectjson).

**The status says "CMake setup failed", "Build failed" or "The game stopped with an error".**
The log opens at the first error; click the status, or **Show first error** in **Tools > Build / Game Log**, to return to it. Fix the first error first: later ones are often caused by it.

**CMake cannot find the 32blit SDK.**
A copied project cannot find the SDK by its relative path. Set the environment variable `32BLIT_DIR` to the SDK folder before starting the editor, then use **File > Reconfigure**.

**"Game executable not found" after a successful build.**
The manifest's `exe` does not match where the build writes the game. For the Visual Studio generator it is usually `build-windows/Debug/game.exe`. Fix the path in `blit-project.json` and reopen the project.

**"Preview requires the 320x240 generic player at platform preview_profiles..."** (or another size).
The project has a 3D resolution in `render3d`, and the preview needs the generic player built for that size. Install the matching runtime profile and add its path under the platform's `preview_profiles`, or set **File > Project Rendering > 3D Resolution** back to **Build default**.

**Windows says it cannot replace the game's `.exe`.**
A copy of the game is still running. Close every game window, or click **Stop**, and build again.

**The game runs on my computer but not on another one.**
Share the whole folder with the game: the executable, the DLL files beside it and the `data` folder. See [Sharing your game](../start/sharing.md).

**A 3D scene works in the editor but not with Run.**
The project is built without the 3D library. Turn on `BLIT_SCENE_3D` in its `CMakeLists.txt`. See [Run a 3D scene](three-d.md#run-a-3d-scene).

**"Live Run needs the 32blit SDK folder."**
The editor cannot find the SDK. Set the environment variable `32BLIT_DIR` to the SDK folder and start the editor again.

**Live Run never reaches "Live Run is on".**
**Live Run** runs `tools/blit-tools/blit_tools.py` from the SDK folder with Python. Check that `python` 3.9 or newer works in a new terminal, and read the log for its error.

**The preview does not show my latest change.**
The preview reads the saved scene once at start. Click **Restart Preview**, which saves your changes first.

**My custom component does nothing in Preview.**
The generic player runs only the SDK's built-in components. Use **Run** to run your own C++ code.

**The game window is black.**
Some graphics drivers fail with SDL's accelerated presenter. Set the environment variable `SDL_RENDER_DRIVER=software` for the game only. Do not start the editor with that setting: its interface becomes much slower.

**A changed Project Rendering setting has no effect.**
A running game keeps the settings it started with. **Stop** it and launch again.

## Log, Live and console

**The log shows nothing from my game.**
Make sure the game was launched by the editor (not attached). Desktop games print as they run; if an old game executable only prints when it exits, rebuild it with the current SDK.

**Warnings are not coloured.**
From your game, only lines that start with exactly `WARNING: ` or `ERROR: ` are coloured. Use `blit::log(blit::LogLevel::Warning, ...)` to get the prefix. See [Logs and console](logs-and-console.md#log-levels-and-colours).

**Live and the console are unavailable.**
They need a connection to a game with a `World`. **Play** does not connect. The status shows **(no World)** when the game has no `World`. For a game you started yourself, use **File > Attach to Running Game...** and start the game with `--bridge 127.0.0.1:<port>`.

**"Enter 127.0.0.1:<port>, with a port from 1 to 65535."**
The bridge only accepts local connections. Enter the address as `127.0.0.1:8765` with the port the game uses.

**A Live field is read-only.**
Entity references and other complex fields cannot be edited live, and entities whose name contains a space or a dot cannot be addressed by the console.

## Effects

**The VFX panel says to select Show Text.**
The `.vfx.json` file has a JSON or format error. Click **Show Text**, fix the line named in the message, save, and click **Show Preview**.

**Play effect is disabled, or the panel names a layer and a sprite.**
A sprite, PNG or audio file that the effect uses is missing or invalid. Fix or restore the file, then click **Reload referenced assets**.

**"Invalid emitter" appears.**
A recipe value is outside its limits. The message lists them. Correct the value, or click **Discard visual edits**. See [Particle recipe](vfx.md#particle-recipe).

**Save is refused for an effect.**
An edit has not been applied yet. Press <kbd>Enter</kbd>, or click **Apply visual edits** or **Discard visual edits**.

**Effects do not move in the 2D scene.**
Turn on **View options... > Play effects** in the Scene Viewport, and check that the entity's `emitting` (or `playing`) box is ticked and its `asset` is set.

## Input bindings

**The game ignores my new bindings.**
Save the `.bindings` file and restart the game: games read it when they start. Check the problems list: a file with an **Error** is rejected as a whole, and the game keeps its previous bindings.

**A key works in the desktop build but not on the device.**
Keyboard and gamepad rows apply only to the desktop build. On the device each action reads its fallback button.

**Actions declared in my code do not appear.**
The panel reads them from `registry.json`. Build the game (or its registry target) so the registry includes them, then reopen the file.

## 2D scenes

**My sprite does not appear in the game.**
Check these in order: the entity has a `Transform2D` and a `Sprite`; `asset` names the sprite without `.sprite.json`; `visible` is ticked; the entity is inside the camera's frame; the scene is saved. Then look at `layer`: a sprite with a smaller number is drawn in front of one with a larger number.

**A wall is drawn, but the player walks through it.**
A tile that looks like a wall is only a picture. Mark it **Solid** in the **Tilesets** panel, and move the player with code that checks the map, such as `GameScene::sweep`. A `BoxCollider2D` on its own does not stop anything either. See [Tilesets](tilesets.md) and [Collision categories](entities.md#collision-categories).

**The letters of my bitmap font are in the wrong places.**
The tile size or the order of the letters does not match the picture. See [Fonts and images](fonts-images.md).

## 3D views and models

**The game does not load a 3D scene, or the log names an unknown component such as `Transform3D`.**
The project builds a 2D game. Choose **File > 3D Game** and click **Run**. You do not need to delete the build folder.

**The 3D view shows an error in its corner.**
The scene could not be prepared, for example because a mesh, material or texture is missing or invalid. Fix the file, then click **View options... > Reload 3D assets**. **Unfinished:** lists components that still need a value; select the entity to see which.

**Bake Light says the SDK's Python tools are needed.**
Install them once with `python -m pip install -e tools/blit-tools` in the SDK folder. If you use another Python, enter it under **Python tools** in the window.

**Files changed outside the editor do not appear in the 3D view.**
Click **Reload 3D assets** in the 3D view's **View options...**, or **Reload 3D Assets** in **Meshes**.

**"Dynamic RigidBody3D needs a rigid/uniform-scale parent", or another physics message.**
The scene breaks one of the rules for bodies and colliders. They are listed in [Rules for bodies](../start/3d-physics.md#rules-for-bodies).

**Objects do not fall in the editor view.**
The view shows the start of the scene and does not run the simulation. Use **Preview** or **Run**.

**A texture is rejected.**
3D textures must be PNG or JPEG images whose width and height are powers of two (such as 64, 128 or 256), at most 2048 pixels. For transparent areas, use a PNG with an alpha channel rather than an RGB image with a black border.

**The 3D view is slow.**
Choose a smaller size in **View > Viewport resolution**. It changes only the editor's views, not the game. See [Viewport resolution](projects.md#viewport-resolution).

**Import is greyed out in the Import Model dialog.**
Save any open material or mesh documents first, and choose a model with a `.obj`, `.gltf`, `.glb` or `.fbx` extension.

**Reimport Model refuses to run.**
Reimport does not overwrite generated files that were edited by hand, and it only works for the user and computer that made the first import. Import the model again under a new name instead.

**A model's colours look flat.**
Gradients from vertex colours blend only with **Gouraud** lighting. Set the `MeshRenderer3D`'s `lighting` to **Gouraud**. See [Vertex colours](meshes-import.md#vertex-colours).

## Components and saving

**My custom component is missing from Add Component.**
The editor lists components from the project's `registry.json`. Build the game once and reopen the project. Check that the file with `SDK_COMPONENT` is also in the sources of `blit_component_metadata` in `CMakeLists.txt`. See [Custom components](entities.md#custom-components).

**Saving is refused because the file changed on disk.**
Another program changed the file after the editor opened it. Close the tab without saving, or revert, and reopen the file to see the new version.

**The editor or the computer stopped before I saved.**
Start the editor and open the same project. **Restore unsaved work?** lists the copies the editor made, usually from a few seconds before it stopped. Choose **Restore**, check the work and save it. See [Safety copies](interface.md#safety-copies).

**The menu bar says "No safety copy".**
The editor could not write a copy, for example because the disk is full. Hover the text to see the reason. Save your work; the editor tries again by itself.
