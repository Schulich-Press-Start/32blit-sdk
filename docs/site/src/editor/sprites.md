---
title: Sprites and clips
order: 60
summary: Create a sprite descriptor from a PNG sheet, set its frame grid, and build named animation clips.
---

A sprite is a `.sprite.json` file that points at a PNG sheet, splits it into equal frames and names animation clips made of those frames. A `Sprite` component on an entity shows it in the scene.

## Open the Sprites panel

Click a `.sprite.json` in **Project Files**, or open the panel with a dock's **+** > **Sprites**.

## Create a sprite

1. Click **+** in **Sprites**.
2. Click a PNG in the list, or (Windows) click **Browse for PNG...** to copy one into the project.
3. Check **Name and path**. The default is `assets/sprite/<png name>`; `.sprite.json` is added, and a number is added if the name is taken.
4. Click **Create draft** (or **Import** for a PNG from outside the project).

![The new sprite dialog](../images/editor/tut-topdown/new-sprite.png)

A new sprite starts as one frame the size of the whole PNG. If the PNG already has a sprite of the same name, the new one starts with its frame size. A draft is not written until you save it.

## Frame grid

Click **Sheet settings**. Choose the PNG, set **Frame size (px)** (width and height, 1 to 2048) and click **Apply grid**. The frame size must divide the PNG exactly. The size is shown next to the button, for example `16 x 16 px frames`.

![Sheet settings for walker.png with Frame size (px) set to 16 by 16, before clicking Apply grid](../images/editor/sprites/sheet-settings.png)

## Atlas cells

**Atlas cells** shows the whole sheet with a grid over its frames, numbered from 0 (left to right, then down). Click a frame to pick it, or type its number in **Cell (zero-based)**; the picked frame has a highlighted border, and hovering a frame shows its number. **Zoom** sets the atlas zoom from 1x to 8x, like the Tilesets atlas, and <kbd>Ctrl</kbd>+wheel over the sheet also zooms.

![A sheet split into four cells](../images/editor/tut-topdown/sprite-grid.png)

## Named clips

| Control | Action |
| --- | --- |
| **Clip** | Choose the clip to edit. |
| **Name**, **Add clip** | Add a clip. It starts with the picked cell, shown for 100 ms. |
| **Rename**, **Delete clip** | Rename or delete the chosen clip. |
| **Loop** | Repeat the clip. When off, it stops on its last frame. |
| **Play** / **Pause**, **Restart** | Preview the clip. |

Under **Frames**:

| Control | Action |
| --- | --- |
| **Append picked cell** | Add the picked cell as the last frame. Up to 1024 frames. |
| Frame list | Select a frame to edit it. |
| **Duration (ms)** | How long the selected frame shows, 1 to 60000 ms. Drag to scrub, or click, type and press <kbd>Enter</kbd>. |
| **Set all** | Give every frame the selected frame's duration. |
| **Use picked cell** | Replace the selected frame's cell. |
| **Move up**, **Move down**, **Remove frame** | Reorder or remove the selected frame. |

![A walk clip with four frames](../images/editor/tut-topdown/walk-clip.png)

## Save and undo

**File > Save Sprite** writes the descriptor; the PNG is not changed. **Edit > Undo** and **Redo** undo sprite edits. An invalid duration entry stays in the box and blocks saving until you fix it or click **Discard unapplied duration inputs**.

## Use a sprite in a scene

- Add a `Sprite` component to an entity that has a `Transform2D`, and choose the sprite in **asset**. **clip** picks a clip; leave it empty for the first clip. See [Entities, prefabs and the inspector](entities.md).
- Or drag the `.sprite.json` from **Project Files** onto the scene in **Scene Viewport**. This creates an entity with `Transform2D` and `Sprite` where you drop it.

Game code chooses which clip plays and when; the editor only stores the clips. The [Top-down scene tutorial](tutorials/top-down-scene.md) uses a sprite from start to finish.
