---
title: Top-down scene from scratch
order: 20
summary: Create a project, paint a map, add a walking player sprite with collision and a camera, write the movement code and play the game.
---

This tutorial makes a small top-down game: a character that walks around a meadow and cannot walk through bushes, fences or rocks. It uses the editor for all the data and about 40 lines of C++ for the movement.

You need the desktop editor on Windows, CMake and a C++ compiler for **Run** (see [Building](../../start/building.md)), and two PNGs: [meadow.png](../../images/editor/tut-tilemap/meadow.png) (tiles) and [walker.png](../../images/editor/tut-topdown/walker.png) (four 16 x 16 walking frames).

## 1. Create the project

1. Choose **File > New Project...**.
2. Choose **2D**.
3. Enter `Meadow Walk` as the **Name**.
4. To keep the project somewhere else, click **Browse for folder...**, pick a parent folder and click **Select Folder**.
5. Click **Create**. The editor creates a `Meadow Walk` folder inside the one shown in **Path** and opens the project.

![The New Project dialog](../../images/editor/tut-topdown/new-project.png)

The new project contains `game.cpp`, `CMakeLists.txt`, `blit-project.json`, an empty `scenes/main.scene` and an empty `assets` folder. See [Projects](../projects.md) for what each file does.

![The new project, with its files in Project Files](../../images/editor/tut-topdown/project-opened.png)

## 2. Make the map

Copy `meadow.png` and `walker.png` into the project's `assets` folder and click **Refresh files** in **Project Files**.

Then follow steps 2 to 18 of [Tilemaps and terrain](tilemap-terrain.md). At the end you have:

- `assets/tileset/meadow.tileset.json`, with `solid` set on the bush (tile 85), fence (tile 86) and rock (tile 88);
- `scenes/main.map`, beside `scenes/main.scene`, with a **Ground** layer of grass with a pond and a dirt path, and a **Props** layer with bushes, a fence, rocks and other props.

Steps 11 to 16 (terrain) are optional for this game; the pond and the path are decoration. Water tiles are not solid, so the player can walk across the pond. If you painted the **Walkable** override of step 17 on a rock, that rock does not block either.

## 3. Create the player sprite

1. Open **Sprites** (dock **+** > **Sprites**) and click **+**.
2. Click `assets/walker.png` in the list. Keep the suggested **Name and path**, `assets/sprite/walker`, and click **Create draft**.

![The new sprite dialog with walker.png chosen](../../images/editor/tut-topdown/new-sprite.png)

3. Click **Sheet settings**, set **Frame size (px)** to 16 by 16 and click **Apply grid**. The atlas now shows four cells, numbered 0 to 3.

![The walker sheet split into four 16 x 16 cells](../../images/editor/tut-topdown/sprite-grid.png)

4. Under **Named clips**, type `walk` in **Name** and click **Add clip**. The clip starts with the selected cell (0).
5. Click cell 1 in the atlas and click **Append picked cell**. Do the same for cells 2 and 3.
6. Select a frame, set **Duration (ms)** to `150`, press <kbd>Enter</kbd>, and click **Set all**. Leave **Loop** ticked.
7. Click **Play** to preview the walk, then choose **File > Save Sprite**.

![The walk clip with four frames](../../images/editor/tut-topdown/walk-clip.png)

## 4. Add the player to the scene

1. Click `scenes/main.scene` in **Project Files**. The scene opens in **Scene Viewport** with the map behind it. Click **Paint: on** so it reads **Paint: off**.
2. In **Entities**, click **Add entity...**, type `player` and click **Create**.

![Adding the player entity](../../images/editor/tut-topdown/add-entity.png)

3. With `player` selected, choose **Add Component > Transform2D**. Set `x` to `96` and `y` to `96`. This is the top-left of the player in world pixels.
4. Choose **Add Component > Sprite** and pick `assets/sprite/walker` in **asset**. Leave **clip** empty to use the first clip, `walk`. The character appears on the map.
5. Choose **Add Component > BoxCollider2D** and set `offset_x` `2`, `offset_y` `4`, `width` `12` and `height` `12`. This is the box that collides with solid tiles. The selected entity shows it as an orange outline.

## 5. Add a camera

1. Click **Add entity...**, type `camera` and click **Create**.
2. Choose **Add Component > Camera2D**.
3. Under **follow**, open the dropdown and choose `@player`. The field's name turns bright and a reset button appears after it, and the camera keeps the player in view. **None** turns following off; **Select target** under the dropdown selects the followed entity.

![The camera's Camera2D component with follow set to @player](../../images/editor/tut-topdown/camera-follow.png)

`clamp_to_map` is on by default, so the view stops at the edges of the map. In the saved scene the camera line reads `Camera2D follow=@player`.

## 6. Save

Choose **File > Save All**. **Run** also saves everything before it starts.

![The scene with the player on the map, saved](../../images/editor/tut-topdown/scene-ready.png)

The saved scene file is plain text:

```text
scene 1 main
entity player
  Transform2D x=96 y=96
  Sprite asset=assets/sprite/walker
  BoxCollider2D height=12 offset_x=2 offset_y=4 width=12
entity camera
  Camera2D follow=@player
```

## 7. Write the movement code

Open `game.cpp` in **Project Files** (it opens in **Documents**) and replace its contents with:

```cpp
#include "game_scene.hpp"

sdk::GameScene game;
bool ready = false;
const float player_speed = 1.0f;

// Load blit-project.json, the startup scene, its map and its sprites.
void init() {
  blit::set_screen_mode(blit::ScreenMode::hires, blit::Size(320, 240));
  ready = game.open();
}

// Move the player with the D-pad (arrow keys on a PC).
// move_against_tiles stops the collider at solid tiles and at the map edges.
void move_player() {
  sdk::Transform2D *position = game.position("player");
  const sdk::BoxCollider2D *shape = game.collider("player");
  if(position == nullptr || shape == nullptr) {
    return;
  }
  blit::Point direction = blit::held_dpad();
  blit::Vec2 step(direction.x * player_speed, direction.y * player_speed);
  game.move_against_tiles(*position, *shape, step);
}

void update(uint32_t time) {
  game.update(time);
  if(ready) {
    move_player();
  }
}

// Draw the scene through the camera that follows the player.
void render(uint32_t time) {
  blit::screen.pen = blit::Pen(16, 25, 45);
  blit::screen.clear();
  blit::Point origin;
  if(!game.camera_origin("camera", origin)) {
    origin = blit::Point(0, 0);
  }
  game.draw(time, origin);
}
```

Save it with <kbd>Ctrl</kbd>+<kbd>S</kbd>.

How collision works: `move_against_tiles` asks the map whether a cell is solid with the same rules the editor shows. A cell is solid when a tile on any layer has the `solid` property, unless a **Solid** or **Walkable** override is painted on it (see [step 17 of the terrain tutorial](tilemap-terrain.md#17-where-solid-walkable-and-inherit-come-from)).

## 8. Play

Click **Run** in the menu bar. The first build configures CMake and compiles the SDK, which takes a few minutes; later builds are quicker. To see progress and errors, open **Tools** (dock **+** > **Tools**) and choose **Build / Game Log**.

When the game window opens, walk with the arrow keys. The player stops at bushes, the fence, rocks and the map edges, and the camera follows.

![The running game: the player has walked into a bush and stopped, and the camera has scrolled with it](../../images/editor/tut-topdown/game-running.png)

To change the level, close the game, edit the map or scene, **Save All**, and click **Run** again.

## If something goes wrong

| Problem | Fix |
| --- | --- |
| **Run** is not on the menu bar. | A game is still running or connected. Click **Stop**. |
| The player walks through rocks. | The rock tile is not marked `solid` in the tileset, or a **Walkable** override is painted on it. Check with **View options... > Show Tile Property > solid**. |
| The player does not move. | Check that the entity key is exactly `player` and that it has both `Transform2D` and `BoxCollider2D`. |
| The view does not follow. | Set **follow** on the camera's `Camera2D` to `player`, and check the entity is called `camera`. |
| The sprite does not show. | The `Sprite` **asset** must be `assets/sprite/walker`, without `.sprite.json`, and the sprite must be saved. |

## Next steps

- Animate only while walking, or flip the sprite with `Sprite.flip_x` when moving left.
- Use `sdk::GridWalker` for tile-by-tile movement, as Garden Walk does.
- [Tilesets](../tilesets.md), [Sprites and clips](../sprites.md) and [Entities, prefabs and the inspector](../entities.md) describe each panel in full.
