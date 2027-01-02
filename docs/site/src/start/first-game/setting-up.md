---
title: Setting up the project
order: 20
summary: Create the Slime Dodge project, add the art, and paint the walled arena on a tilemap with a solid wall tile.
---

In this part you create the project, add the art and make the arena: a field of grass surrounded by a stone wall that the player cannot cross.

## Create the project

1. Start the editor and choose **File > New Project...**.
2. Choose **2D**.
3. Type `Slime Dodge` as the **Name**.
4. To keep the project somewhere else, click **Browse for folder...**, pick a parent folder and click **Select Folder**.
5. Click **Create**. The editor creates a `Slime Dodge` folder inside the one shown in **Path** and opens the project.

![The New Project dialog](../../images/start/first-game/new-project.png)

The new project already builds and runs. [Project layout](../project-layout.md) explains its files; for this tutorial you need three of them: `game.cpp` (your code), `scenes/main.scene` (the startup scene) and `blit-project.json` (the project settings).

## Add the art

Download [slime-dodge-art.zip](../../images/start/first-game/slime-dodge-art.zip) and extract it into the project's `assets` folder. It holds:

| File | What it is |
| --- | --- |
| `player.png` | The player: two idle frames and two walk frames, 16 x 16 pixels each |
| `slime.png` | The enemy: two 16 x 16 frames |
| `coin.png` | A spinning coin: four 16 x 16 frames |
| `arena.png` | 16 x 16 tiles, four per row. Row 1: grass, grass with flowers, stone wall and dirt. Rows 2 to 5: the 16 ways grass and dirt can meet, for the terrain brush |
| `coin.wav`, `hit.wav` | Sound effects for picking up a coin and for losing |

Then click **Refresh files** at the top of **Project Files**. The files appear under `assets`.

![Project Files with the art in the assets folder](../../images/start/first-game/project-files.png)

## Make the tileset

A tileset cuts a PNG into tiles and stores properties for each tile. The wall needs the `solid` property so the player cannot walk through it.

1. Open **Tilesets** (dock **+** > **Tilesets**) and click **+**.
2. In **Project PNG**, choose `assets/arena.png`. Keep the suggested name `assets/tileset/arena`, set **Tile size (px)** to `16` and click **Import**.
3. Click **Settings**, type `solid` in **New property name**, click **Add Property**, and click outside the popup to close it.
4. Click the wall tile (tile 3) in the atlas and tick **solid**.
5. Save the tileset with <kbd>Ctrl</kbd>+<kbd>S</kbd> (**File > Save Tileset**).

![The arena tileset with the wall tile selected and solid ticked](../../images/start/first-game/tileset-solid.png)

## Paint the arena

The game window is 320 x 240 pixels, which is 20 x 15 tiles of 16 pixels. The map has exactly that size, so the whole arena fits on the screen and needs no camera.

1. Click `scenes/main.scene` in **Project Files** to open it in **Scene Viewport**.
2. Click **+** at the end of the viewport's tab row and choose **New Tilemap**.
3. Set **Width / Height (cells)** to `20` and `15`, choose `assets/tileset/arena.tileset.json` as the **Tileset**, keep the name `main` and click **Create**. The map opens in its own tab, with **Paint: on** and the **Ground** layer as the paint target.
4. In **Tilesets**, click the grass tile. Choose the **Fill** tool and click the map: every cell becomes grass.
5. Click the wall tile and choose **Rect**. Drag along the top row of the map, then the bottom row, the left column and the right column.
6. Click the flower tile, choose **Pencil**, and click a few cells. Do the same with the dirt tile, or use **Rect** for small patches.
7. Choose **File > Save All**.

![The finished arena in the main scene: grass, flowers and dirt inside a stone wall](../../images/start/first-game/arena-map.png)

The map is saved as `scenes/main.map`, beside `scenes/main.scene`, so the scene uses it.

## Blend the dirt into the grass

The dirt patches have hard square edges. A **terrain set** tells the editor which tile has grass or dirt in each corner, so a terrain brush can pick the tile that joins dirt and grass smoothly. Rows 2 to 5 of `arena.png` hold one tile for every mix of grass and dirt corners.

1. In the `arena.tileset.json` tab of **Tilesets**, find **Terrain / Wang Sets** (collapse **Tile Animation** to make room). Type `Ground` in the set name box and click **Create Set**. **Tags** shows **Corner**.
2. Click the grass tile (tile 1), type `Grass` in **New terrain name** and click **Add Terrain Color**. Untick **Tag terrain**, click the dirt tile (tile 4), type `Dirt` and click **Add Terrain Color**. The selected tile becomes each terrain's representative tile, and each new terrain gets its own tag colour. To make the Dirt tags match the dirt art, choose **Dirt** in **Tag color**, click the **Terrain color** swatch, enter `#B07838` and click **Apply**.
3. With **Tag terrain** unticked, drag across rows 2 to 5 of the atlas and click **Detect Tags From Art** under **Detect from art**. Then select the grass tile, the flower tile and the dirt tile one at a time and click **Detect Tags From Art** for each. Every corner is now tagged with the terrain its colour matches, and **Coverage** says "Every combination has a tile." Save the tileset.

![The tagged atlas with Tag terrain ticked: green corners are Grass, brown corners are Dirt; the wall stays untagged](../../images/start/first-game/terrain-tags.png)

Now paint with the terrain:

1. Click the `scenes/main.map` tab. In the viewport toolbar, open the brush dropdown (it reads **Tiles**), point at **Ground** and choose **Dirt**.

![The brush dropdown with the Ground terrain set](../../images/start/first-game/terrain-brush.png)

2. Choose **Pencil** and click each cell of both dirt patches. Each click makes the corners of that cell dirt and picks matching tiles for the cell and its neighbours, so the edges round off.
3. Drag from one patch to the other to draw a dirt path between them, then choose **File > Save All**.

![The arena after terrain painting: rounded dirt patches joined by a path](../../images/start/first-game/terrain-painted.png)

[Tilemaps and terrain](../../editor/tutorials/tilemap-terrain.md) explains terrain sets, tagging by hand, coverage and the other brushes in depth.

Next: [the player](the-player.md).
