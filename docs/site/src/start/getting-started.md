---
title: Getting started
order: 10
summary: Installing the SDK and editor, making a first project and running it.
---

This page takes you from nothing to a running game on a Windows desktop. It uses the editor to create the project, because the editor writes every file a scene game needs. You can do the same by hand from the SDK's `templates/scene-game` folder.

## What you need

| Tool | Needed for |
| --- | --- |
| The editor kit, or a checkout of this SDK | The SDK source, the editor and (in the kit) a prebuilt generic player |
| A C++ compiler and CMake 3.21 or later | Building your own game code. See [Building on Windows](building.md). |
| Python 3.9 or newer, on the `PATH` | Only for the editor's **Live Run** button, which rebuilds and restarts the game when you save |

The packaged editor kit has `Editor/32blit-editor.exe` and a sibling `32blit-sdk` folder. Extract the whole kit to a writable folder and keep that layout: the editor finds the SDK next to it. In an SDK checkout, build the editor yourself as described in `editor/README.md`, or set the `32BLIT_DIR` environment variable to the SDK folder before you start an editor from elsewhere.

You can look at your scenes without a compiler: the kit's generic player shows every built-in component. You need a compiler as soon as the game has its own C++ rules.

## Make a project

1. Start the editor and choose **File > New Project...**.
2. Choose **3D** or **2D**. For this page, choose **2D**.
3. Enter a **Name** (letters, digits, spaces, hyphens or underscores).
4. Check **Path**, the folder that the project folder goes into. Click **Browse for folder...** to pick another.
5. Click **Create**. The editor creates a child folder with the project name and opens it.

The new project already builds and runs. It contains a manifest, a startup scene, an `assets/` folder, a component registry and the source of a generic scene game. In a 2D project the scene and the folder are empty. A 3D project starts with a floor, a camera and a sun. [Project layout](project-layout.md) explains each file, and the editor manual's [Projects](../editor/projects.md) page covers the dialog and the manifest fields.

For a 3D game, choose **3D** in step 2 and follow [Your first 3D scene](../editor/tutorials/first-3d-scene.md). To turn a 2D project into a 3D game later, choose **File > 3D Game**.

## Run it

The menu bar shows the launch items the project supports:

- **Preview** runs the kit's generic player on the saved scene. It needs no compiler but runs no game-specific C++.
- **Run** configures the project with CMake, builds its `game` target in Debug and starts it. Use this once you write code.
- **Live Run** builds, starts the game and rebuilds it each time you save. It needs Python 3.9 or newer on the `PATH`.

**Preview**, **Run** and **Live Run** save your changes first. The output of CMake, the compiler and the running game appears in **Tools > Build / Game Log**.

## Change the code

Open `game.cpp` in your code editor. A scene game is three functions and a `GameScene`:

```cpp
#include "game_scene.hpp"

sdk::GameScene game;

// Called once at startup.
void init() {
  blit::set_screen_mode(blit::ScreenMode::hires, blit::Size(320, 240));
  game.open();
}

// Called every 10 ms of game time.
void update(uint32_t time) {
  game.update(time);
}

// Called once per displayed frame.
void render(uint32_t time) {
  blit::screen.pen = blit::Pen(20, 22, 30);
  blit::screen.clear();
  game.draw(time);
  game.draw_ui();
}
```

`open()` reads `blit-project.json`, loads the startup scene and its art, and returns `false` (after logging the reason) when the scene cannot be loaded. `draw()` paints the map layers, sprites and effects; `draw_ui()` paints any screen layouts on top.

Add a rule, for example moving an entity called `player` with the D-pad:

```cpp
#include "game_scene.hpp"

sdk::GameScene game;

void move_player() {
  sdk::Transform2D *player = game.position("player");
  if (player == nullptr) {
    return;
  }
  const float speed = 60.0f; // pixels per second
  const float step_seconds = blit::update_interval_ms / 1000.0f;
  player->x = player->x + blit::held_dpad().x * speed * step_seconds;
  player->y = player->y + blit::held_dpad().y * speed * step_seconds;
}

void update(uint32_t time) {
  sdk::GameSceneUpdate frame = game.update(time);
  if (frame.paused || frame.consumed) {
    return;
  }
  move_player();
}
```

Give an entity the name `player` and a `Transform2D` in the editor, save, and click **Run**.

## Where to go next

- [Your first game](first-game/your-first-game.md): build a small, complete game step by step, from an empty project to a finished game with a menu, sound and a saved high score.
- [Example projects](examples.md): open and play the games in the SDK. [Pong, step by step](pong.md) explains the code of one.
- [3D scenes in code](3d-scenes.md) and the editor's [3D scenes](../editor/three-d.md): everything for a 3D game.
- [Building on Windows](building.md): compilers, presets, VS Code and release builds.
- [Sharing your game](sharing.md): what to give to other people, licences and credits.
- [Game loop and units](game-loop.md): when each function runs and which units the SDK uses.
- [World and scenes](../api/world.md) and [Game scene](../api/game_scene.md): entities, components and everything `GameScene` does.
- [SDK conventions](conventions.md): the rules every SDK API follows.
