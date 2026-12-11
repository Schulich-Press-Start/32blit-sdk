---
title: Tilemaps and terrain
order: 10
summary: Step by step, turn an atlas PNG into a tileset, mark solid tiles, paint a map on layers, then tag terrain and paint paths with automatic transitions.
---

This tutorial builds a small meadow map. You will import a tileset, mark some tiles as solid, paint two layers, and then set up a terrain so the editor chooses the right edge and corner tiles when you paint a dirt path through grass.

You need an open project (see [Projects](../projects.md)) and the example atlas [meadow.png](../../images/editor/tut-tilemap/meadow.png). It has 16 px tiles: 16 grass and dirt transition tiles in the first four rows, then a bush, a fence, flowers and a rock.

![The meadow atlas, enlarged](../../images/editor/tut-tilemap/meadow.png)

## 1. Put the PNG in the project

Copy `meadow.png` into the project's `assets` folder, then click **Refresh files** in **Project Files**. The PNG appears under `assets`.

## 2. Open the Tilesets panel

**Tilesets** is closed in a new project. Click the **+** at the end of a dock's tab row and choose **Tilesets**. The bottom dock is a good place while you work on the tileset; drag the divider above it upwards to give it more room.

## 3. Import the tileset

1. In **Tilesets**, click **+**. The **Import Tileset PNG** dialog opens.
2. In **Project PNG**, choose `assets/meadow.png`.
3. Keep the suggested **Name and path**, `assets/tileset/meadow`. The editor adds `.tileset.json`.
4. Set **Tile size (px)** to `16`. The width and height of the PNG must both be whole multiples of the tile size.
5. Click **Import**.

![The Import Tileset PNG dialog with the meadow PNG and a tile size of 16](../../images/editor/tut-tilemap/import-tileset.png)

The new tileset opens in its own tab. The left side shows the atlas, the right side shows the properties of the selected tile. Use the **Zoom** slider above the atlas to make the tiles bigger. Hover a tile to see its number, column and row.

![The imported tileset: the atlas on the left, tile properties on the right](../../images/editor/tut-tilemap/tileset-opened.png)

Tile numbers start at 1 in the top-left corner and go left to right, then top to bottom. Tile 0 always means an empty cell.

> Note: **Browse for PNG...** in the import dialog copies a PNG from outside the project into it, next to the tileset.

## 4. Define the solid property

Tile properties are named flags, such as `solid`, that you set per tile. The game reads them; the editor only stores them.

1. Click **Settings** in the properties column.
2. Under **Tileset Properties**, type `solid` in **New property name** and click **Add Property**.
3. Click outside the popup to close it.

![Tileset Settings with the solid property added](../../images/editor/tut-tilemap/tileset-settings.png)

The same popup holds **Tile size (px)** and the optional **Transparent RGB** colour key. **Delete** beside a property removes it from every tile after asking you to confirm.

## 5. Set and clear a tile property

1. Click the rock in the atlas. The properties column now reads **Tile 20 properties**.
2. Tick **solid**.
3. Do the same for the bush and the fence.

To clear a property, select the tile and untick it. Hover a tile in the atlas to check: the tooltip lists its properties.

![The rock selected with solid ticked; the tooltip shows Properties: solid](../../images/editor/tut-tilemap/rock-solid.png)

The tab shows a dot while the tileset has unsaved changes. Choose **File > Save Tileset** to write `assets/tileset/meadow.tileset.json`.

## 6. Create a map

1. Open `scenes/main.scene` from **Project Files**, so the new map is created beside it.
2. In **Scene Viewport**, click **+** at the end of the tab row and choose **New Tilemap**.
3. Keep **Width / Height (cells)** at 32 by 24, choose `assets/tileset/meadow.tileset.json` as the **Tileset**, and keep the name `main` in `scenes`.
4. Click **Create**.

![The New Tilemap dialog](../../images/editor/tut-tilemap/new-tilemap.png)

The editor creates `scenes/main.map` with one empty layer called **Ground**, and `scenes/main.map.json`, which names the tileset. Because the map has the same folder and name as `scenes/main.scene`, the scene uses it. The map opens in its own tab with **Paint: on** and **Ground** as the paint target.

## 7. Fill the ground with grass

1. In **Tilesets**, click the all-grass tile (tile 1). It becomes the brush.
2. In the viewport toolbar, choose the **Fill** tool (or press <kbd>G</kbd>).
3. Click anywhere on the map. Every connected empty cell of **Ground** becomes grass.

![The map filled with grass using the Fill tool](../../images/editor/tut-tilemap/fill-grass.png)

## 8. Add a layer for props

Props such as bushes and fences go on their own layer, so you can change them without touching the ground.

1. Open **Layers** (dock **+** > **Layers**).
2. Click **+ Layer**, type `Props` and click **Create**. The new layer becomes the paint target.

![Naming the new layer](../../images/editor/tut-tilemap/add-layer.png)

3. With **Props** selected, set **Order** to `0` in **Layer properties** and press <kbd>Enter</kbd>. Lower numbers draw in front, so **Props** (0) now draws over **Ground** (1).

![The Layers panel with Props selected and its Order set to 0](../../images/editor/tut-tilemap/layers-props.png)

## 9. Paint, drag and erase

With **Props** selected in **Layers**:

- **Paint one tile:** pick the bush in **Tilesets**, choose **Pencil** (<kbd>B</kbd>) and click a cell.
- **Drag-paint:** hold the left button and drag. Every cell under the pointer is painted, and the whole drag is one undo step.
- **Paint an area:** choose **Rect** (<kbd>R</kbd>) and drag a rectangle.
- **Stamp:** drag across several tiles in the atlas to pick them all as one brush.
- **Erase:** click **Eraser** above the atlas (or press <kbd>E</kbd>) and click or drag over cells. Erasing only clears the target layer.
- **Pick from the map:** right-click a cell to make its tile the brush.

A translucent preview under the pointer shows what the next click paints. Undo a stroke with <kbd>Ctrl</kbd>+<kbd>Z</kbd>.

![Bushes, a fence row, flowers and rocks painted on the Props layer](../../images/editor/tut-tilemap/props-painted.png)

## 10. Layer order and visibility

The checkbox beside each layer in **Layers** hides or shows it in the editor only. Untick **Props** to see the ground underneath. While the target layer is hidden, the viewport explains why you cannot paint on it.

![Props hidden: only the grass shows, and the viewport says to show the target layer](../../images/editor/tut-tilemap/props-hidden.png)

To hide a layer in the game, untick **Authored visible** in **Layer properties** instead. Tick **Props** again before you continue.

## 11. What a terrain set is

A terrain set tells the editor which tiles join which. Each tile is described by what is in its corners: "grass in the top-left, dirt in the other three", and so on. When you paint dirt onto the map with a terrain brush, the editor looks at the corners each cell must have and picks the tile that matches. You paint "dirt" and get the right edges and corners for free.

The meadow atlas is a corner set with two terrains, **Grass** and **Dirt**. Every corner is either grass or dirt, so there are 2 x 2 x 2 x 2 = 16 combinations, and the atlas has one tile for each.

There are three kinds of set:

| Kind | Each tile describes | Typical use |
| --- | --- | --- |
| **Corner** | Its 4 corners | Areas such as grass, dirt, water |
| **Edge** | Its 4 edges | Lines such as roads and fences |
| **Mixed (edges + corners)** | All 8 | Art that needs both |

## 12. Create the set and its terrains

Give the tileset tab more room first (drag the dock divider up). In the properties column, find **Terrain / Wang Sets** (collapse **Tile Animation** to save space).

1. Type `Ground` in the set name box and click **Create Set**. **Tags** shows **Corner**, which is what this atlas needs. **Tag terrain** above the atlas turns on.
2. Type `Grass` in **New terrain name** and click **Add Terrain Color**.
3. Type `Dirt` and click **Add Terrain Color** again.

Every new terrain starts with the same green colour, and its **Representative tile** is the tile that was selected when you added it. Fix both now:

4. With **Dirt** chosen as the **Tag color**, click the **Terrain color** swatch, enter a brown such as `#B07838` and click **Apply**.

![The terrain colour picker](../../images/editor/tut-tilemap/terrain-color-picker.png)

5. Untick **Tag terrain**, click the all-dirt tile (tile 16), and click **Use Selected Tile** under **Representative tile**.
6. Choose **Grass** in **Tag color**, click the all-grass tile (tile 1), and click **Use Selected Tile**.

The colour only shows terrain tags in the editor. Pick colours that are easy to tell apart and that stand out against the art.

## 13. Tag the corners

Tick **Tag terrain** again. Now a click on the atlas does not select a tile; it labels one corner of a tile with the current **Tag color**.

**The four corner areas.** In a Corner set, each tile is split into four squares: top-left, top-right, bottom-left and bottom-right. Each square stands for the terrain at that corner of the tile. Hover a tile: a white outline shows which corner the next click labels.

1. Choose **Grass** in **Tag color**.
2. Click all four corners of tile 1. Each corner gets a light green fill with an outline in the terrain colour. Outlines join where neighbouring corners have the same terrain.

![Tile 1 with all four corners tagged Grass](../../images/editor/tut-tilemap/tag-first-tile.png)

3. Click every other corner that shows grass in the art.
4. Choose **Dirt** in **Tag color** and click every corner that shows dirt. You can also hold the button and drag across corners.

Tag each corner by what the art shows there. When you are done, every one of the 16 tiles has four tagged corners, and the props in the bottom row are untagged.

![All 16 transition tiles tagged: green corners are Grass, brown corners are Dirt; the props row stays untagged](../../images/editor/tut-tilemap/tag-all.png)

To check a tile, hover it: the tooltip lists its terrain, for example "top-left Dirt, top-right Grass, ...". Under **Selected tile** in the properties column, the circles around the enlarged tile show the same tags as numbers (0 is no terrain, 1 is the first terrain, and so on).

> Tip: **Detect from art** can tag a whole block at once. With **Tag terrain** off, drag across the transition tiles in the atlas and click **Detect Tags From Art**. Each corner gets the terrain whose representative tile has the closest colour. Check the result on the atlas; **Undo Detection** puts the old tags back.

## 14. Why tiles go dark, and how to make them bright again

While **Tag terrain** is ticked, every tagged corner is drawn with a tint in its terrain colour. A dark terrain colour, such as the brown used for Dirt, makes those tiles look darker than the art. Nothing has happened to the PNG; the tint is only an editor overlay.

- **To remove a tag**, right-click the corner (or right-drag across several corners). The tint goes away and that corner has no terrain again. Choosing **0: No terrain** as the **Tag color** and left-clicking does the same.
- **To see the plain art without removing tags**, untick **Tag terrain**. The tags stay in the tileset; only the overlay is hidden.

![Left: the top-left corner of tile 2 untagged with a right-click. Right: Tag terrain unticked, so no tile is tinted](../../images/editor/tut-tilemap/untag-corner.png)

![The same atlas with Tag terrain unticked](../../images/editor/tut-tilemap/tag-terrain-off.png)

If you right-clicked a corner by mistake, choose its terrain in **Tag color** and left-click it again.

## 15. Check coverage and save

Scroll to **Coverage** in the properties column. It counts the corner combinations painting can ask for. "Every combination has a tile." means the terrain brush can always find a tile. Otherwise each missing combination is drawn as a small swatch; hover it to read which corners it needs, or click it to give the selected tile those tags.

![Coverage: every combination has a tile. Below it, Detect from art and the Selected tile editor](../../images/editor/tut-tilemap/coverage.png)

Choose **File > Save Tileset**. The terrain set, its colours and all tags are stored in `meadow.tileset.json`. The PNG is not changed.

## 16. Paint with terrain

1. In **Layers**, click **Ground** to make it the target. Terrain painting changes the tiles of the target layer, so it must be the layer that holds the grass.
2. Make sure **Paint: on** is shown in the viewport toolbar.
3. Open the brush dropdown (it reads **Tiles**), point at **Ground** and choose **Dirt**.

![The brush dropdown: Tiles, Solid, Walkable, Inherit and the Ground terrain set](../../images/editor/tut-tilemap/brush-menu.png)

4. Drag a path across the grass with the **Pencil**.

![A dirt path painted with the terrain brush: edge and corner tiles were chosen automatically](../../images/editor/tut-tilemap/terrain-path.png)

Each dab sets the corners of the cell under the pointer to Dirt, then replaces that cell and its eight neighbours with the tiles whose corners match. That is why the path gets smooth edges and corners even though you only chose "Dirt".

Choose **Ground > Grass** in the dropdown to paint grass back over the path, or **No terrain (transition eraser)** to remove terrain while keeping the neighbours consistent. Choosing a tile in **Tilesets**, or **Tiles** in the dropdown, leaves terrain mode.

In **Tilesets**, **Paint Map With This Terrain** selects the same brush for the open map. Tag changes apply to that brush at once, so you can tag, paint and tag again before you save.

## 17. Where Solid, Walkable and Inherit come from

The same dropdown has three collision brushes. They do not change the art and need no layer:

| Brush | Effect on the cell |
| --- | --- |
| **Solid** | Always blocks, whatever its tiles say. |
| **Walkable** | Never blocks, even if a tile in it is solid. |
| **Inherit** | Removes the override. The cell is solid if a tile in any of its layers has the tileset's `solid` property. |

So by default every cell is **Inherit**: its collision comes from the `solid` flags you set in step 5. With one of these brushes chosen, an amber overlay marks every solid cell, and hovering a cell says whether it has a "Solid override", a "Walkable override", or "Inherits native tile solidity".

![The solid overlay: bushes, fence and rocks are solid from the tileset; the rock under the pointer has a Walkable override](../../images/editor/tut-tilemap/solid-overlay.png)

Overrides are saved in `scenes/main.map.json`. To see the overlay without painting, choose **View options... > Show Tile Property > solid**.

## 18. Save the map

Choose **File > Save Map** (or **File > Save All**). The tiles go into `scenes/main.map`. Save the tileset as well if its tab shows a dot.

## Common mistakes

| Problem | Cause and fix |
| --- | --- |
| Clicking a tile in the atlas does not select it as the brush. | **Tag terrain** is ticked, so clicks label corners instead. Untick it. |
| The terrain brush paints nothing and the viewport names missing corners, for example "top-left Grass, top-right Dirt". | No tile is tagged with that combination. Tag one (see **Coverage**), or fix a mistagged tile. |
| Painting terrain on an empty layer fails. | The cells there have no terrain, so a transition to "no terrain" is needed. Paint terrain on the layer that holds the base terrain (here **Ground**), or tick **Count edges against unpainted cells** in **Coverage** to see which tiles are missing. |
| The path tiles look wrong. | A corner was tagged with the wrong terrain. Hover the tiles to check their tags against the art. |
| Both terrains show the same colour in the atlas. | New terrains all start green. Change the **Terrain color** of each one. |
| Tiles look dark in the atlas. | That is the tag tint. See step 14. |
| A prop hides the path under it. | The prop tiles in this atlas have a grass background. Erase the prop from **Props** or paint the path around it. |
| Painting does nothing on a layer. | The layer is hidden in **Layers** or **Locked for painting**. The viewport says which. |
| Collision still blocks after you untick `solid`. | A **Solid** override is painted on the cell. Paint **Inherit** over it. |

## Next steps

- Put a character on this map and walk it around: [Top-down scene from scratch](top-down-scene.md).
- All tileset controls are listed in [Tilesets](../tilesets.md).
