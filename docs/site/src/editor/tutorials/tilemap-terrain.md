---
title: Tilemaps and terrain
order: 10
summary: Step by step, turn an atlas PNG into a tileset, mark solid tiles, paint a map on layers, then give Grass, Dirt and Water their own colours, tag the tiles and paint a pond and a path with automatic transitions.
---

This tutorial builds a small meadow map. You will import a tileset, mark some tiles as solid and paint two layers. Then you set up three terrains, Grass, Dirt and Water, each with its own colour, so the editor chooses the right edge and corner tiles when you paint a pond and a dirt path through the grass.

You need an open project (see [Projects](../projects.md)) and the example atlas [meadow.png](../../images/editor/tut-tilemap/meadow.png). It has 16 px tiles in 12 columns:

- The first four rows hold three blocks of 4 x 4 transition tiles: grass and dirt on the left, grass and water in the middle, dirt and water on the right.
- The next three rows hold the 36 tiles where grass, dirt and water all meet.
- The last row holds props on a transparent background: a bush, a fence, flowers, a rock, a lily pad, reeds, a stump and mushrooms.

![The meadow atlas, enlarged four times](../../images/editor/tut-tilemap/meadow-preview.png)

## 1. Put the PNG in the project

Copy `meadow.png` into the project's `assets` folder, then click **Refresh files** in **Project Files**. The PNG appears under `assets`.

## 2. Open the Tilesets panel

**Tilesets** is closed in a new project. Click the **+** at the end of a dock's tab row and choose **Tilesets**. The bottom dock is a good place while you work on the tileset; drag the divider above it upwards to give it more room.

## 3. Import the tileset

1. In **Tilesets**, click **+**. The **Import Tileset PNG** dialog opens.
2. In **Project PNG**, choose `assets/meadow.png`.
3. Set **Tile size (px)** to `16`. The width and height of the PNG must both be whole multiples of the tile size.
4. Keep the suggested **Name**, `meadow`, and **Path**, `assets/tileset`. The editor adds `.tileset.json`.
5. Click **Import**.

![The Import Tileset PNG dialog with the meadow PNG and a tile size of 16](../../images/editor/tut-tilemap/import-tileset.png)

The new tileset opens in its own tab. The left side shows the atlas, the right side shows the properties of the selected tile. The atlas opens at a zoom that fills the dock. To see the whole atlas, set **Zoom** to `4x`: <kbd>Ctrl</kbd>+click the **Zoom** slider above the atlas, type `4` and press <kbd>Enter</kbd>, or hold <kbd>Ctrl</kbd> and turn the mouse wheel over the atlas. Hover a tile to see its number, column and row.

![The imported tileset: the atlas on the left, tile properties on the right](../../images/editor/tut-tilemap/tileset-opened.png)

Tile numbers start at 1 in the top-left corner and go left to right, then top to bottom, 12 to a row. Tile 0 always means an empty cell. The tooltip counts columns and rows from 0.

> Note: **Browse for PNG...** in the import dialog copies a PNG from outside the project into it, next to the tileset.

## 4. Define the solid property

Tile properties are named flags, such as `solid`, that you set per tile. The game reads them; the editor only stores them.

1. Click **Settings** in the properties column.
2. Under **Tileset Properties**, type `solid` in **New property name** and click **Add Property**.
3. Click outside the popup to close it.

![Tileset Settings with the solid property added](../../images/editor/tut-tilemap/tileset-settings.png)

The same popup holds **Tile size (px)** and the optional **Transparent RGB** colour key. **Delete** beside a property removes it from every tile after asking you to confirm.

## 5. Set and clear a tile property

1. Click the rock in the bottom row of the atlas. The properties column now reads **Tile 88 properties**.
2. Tick **solid**.
3. Do the same for the bush (tile 85) and the fence (tile 86).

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

While you paint, the map needs the room more than the tileset does. Click **+** in the tab row of the right-hand dock and choose **Tilesets**: the panel moves there. Set its **Zoom** to `2x`, then drag the divider above the bottom dock down and click **Fit Map** in the viewport.

## 7. Fill the ground with grass

1. In **Tilesets**, click the all-grass tile (tile 1). It becomes the brush.
2. In the viewport toolbar, choose the **Fill** tool (or press <kbd>G</kbd> while the viewport has focus).
3. Click anywhere on the map. Every connected empty cell of **Ground** becomes grass.

![The map filled with grass using the Fill tool](../../images/editor/tut-tilemap/fill-grass.png)

## 8. Add a layer for props

Props such as bushes and fences go on their own layer, so you can change them without touching the ground.

1. Open **Layers** (dock **+** > **Layers**; the right-hand dock has room for it).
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

A translucent preview under the pointer shows what the next click paints. Undo a stroke with <kbd>Ctrl</kbd>+<kbd>Z</kbd>. Keep the middle and the lower left of the map free: the pond and the path go there later.

![Bushes, a fence row, flowers, rocks, a stump and mushrooms painted on the Props layer](../../images/editor/tut-tilemap/props-painted.png)

The props have a transparent background, so whatever is on **Ground** shows around them.

> Warning: Check the tool before you click. With **Fill** still chosen, one click on the empty **Props** layer fills all of it. Undo, or choose **Eraser** and click once with **Fill** to clear it again.

## 10. Layer order and visibility

The checkbox beside each layer in **Layers** hides or shows it in the editor only. Untick **Props** to see the ground underneath. While the target layer is hidden, the viewport explains why you cannot paint on it.

![Props hidden: only the grass shows, and the viewport says to show the target layer](../../images/editor/tut-tilemap/props-hidden.png)

To hide a layer in the game, untick **Authored visible** in **Layer properties** instead. Tick **Props** again before you continue.

## 11. What a terrain set is

A terrain set tells the editor which tiles join which. Each tile is described by what is in its corners: "dirt in the top-left, grass in the other three", and so on. When you paint water onto the map with a terrain brush, the editor works out which terrain each corner of the cells around the pointer must have and picks the tile that matches. You paint "Water" and get the shore tiles for free.

The meadow atlas is a corner set with three terrains, **Grass**, **Dirt** and **Water**. Each corner can be any of the three, so there are 3 x 3 x 3 x 3 = 81 combinations, and the first seven rows of the atlas have one tile for each. Inside each 4 x 4 block the tiles follow the same order: the first tile has the block's first terrain in all four corners, the last tile has its second terrain in all four.

| Tile | Corners |
| --- | --- |
| 1 | All grass |
| 40 | All dirt (last tile of the grass and dirt block) |
| 44 | All water (last tile of the grass and water block) |

There are three kinds of set:

| Kind | Each tile describes | Typical use |
| --- | --- | --- |
| **Corner** | Its 4 corners | Areas such as grass, dirt, water |
| **Edge** | Its 4 edges | Lines such as roads and fences |
| **Mixed (edges + corners)** | All 8 | Art that needs both |

## 12. Create the set and its three terrains

Terrain work needs a big tileset tab. Click **+** in the bottom dock's tab row and choose **Tilesets** to move the panel back there, drag the divider above it up as far as it goes, and set **Zoom** to `4x`. In the properties column, find **Terrain / Wang Sets** (collapse **Tile Animation** to save space).

1. Type `Ground` in the set name box and click **Create Set**. **Tags** shows **Corner**, which is what this atlas needs. **Tag terrain** above the atlas turns on.
2. Untick **Tag terrain**, so that a click on the atlas selects a tile again.
3. Click tile 1, type `Grass` in **New terrain name** and click **Add Terrain Color**.
4. Click tile 40, type `Dirt` and click **Add Terrain Color**.
5. Click tile 44, type `Water` and click **Add Terrain Color**.

The tile that is selected when you add a terrain becomes its **Representative tile**, so each terrain now points at its own full tile. If one is wrong, choose the terrain in **Tag color**, click the right tile and click **Use Selected Tile**.

## 13. Give each terrain its own colour

Each terrain has a colour. It is for you, in the editor only: it marks the corners you tag on the atlas and fills the swatches in **Coverage**. The game never sees it, the PNG does not change, and the map shows the real tiles. The colour is saved in the `.tileset.json` with the terrain.

Each new terrain takes the next unused colour from a palette of light colours, so Grass, Dirt and Water already got `#5CE65C`, `#E8A050` and `#80EEFF`, the colours in the table below. To change a terrain's colour:

1. Choose the terrain in **Tag color**. The fields below it, **Terrain name**, **Terrain color** and **Representative tile**, now belong to that terrain. The hex value is shown beside the colour swatch.
2. Click the colour swatch under **Terrain color**. A colour picker opens beside it, with the terrain's name in its title.
3. Click the hex box under the picker, select its text, type the colour and press <kbd>Enter</kbd>.
4. Click **Apply**. **Cancel**, <kbd>Esc</kbd> or a click outside the picker keeps the old colour.

![Setting Water's colour: the hex box holds #80EEFF](../../images/editor/tut-tilemap/terrain-color-picker.png)

These are the colours the palette gives, and why they work:

| Terrain | Colour | Why |
| --- | --- | --- |
| Grass | `#5CE65C` | A light green, brighter than the grass in the art. |
| Dirt | `#E8A050` | A light, warm brown. |
| Water | `#80EEFF` | A pale blue. The deep blue of the water art would hide a tag in the same blue. |

![Tag color set to Grass, Dirt and Water in turn: each terrain has its own name, swatch and representative tile](../../images/editor/tut-tilemap/terrain-colors.png)

Good tag colours are easy to tell apart from each other and stand out against the art they sit on. Light colours work best; step 14 shows why.

## 14. Tag the corners by hand

Tick **Tag terrain** again. Now a click on the atlas does not select a tile; it labels one corner of a tile with the terrain chosen in **Tag color**.

**The four corner areas.** In a Corner set, each tile is split into four squares: top-left, top-right, bottom-left and bottom-right. Each square stands for the terrain at that corner of the tile. Hover a tile: a white outline shows which corner the next click labels.

1. Choose **Grass** in **Tag color**.
2. Click all four corners of tile 1. Each corner gets a light green fill with an outline in the Grass colour. Outlines join where neighbouring corners have the same terrain.

![Tile 1 with all four corners tagged Grass; the white outline on tile 2 shows the corner under the pointer](../../images/editor/tut-tilemap/tag-first-tile.png)

3. Still with **Grass**, click every corner in the grass and dirt block (tiles 1 to 4, 13 to 16, 25 to 28 and 37 to 40) that shows grass in the art.
4. Choose **Dirt** and click every corner in that block that shows dirt. You can also hold the button and drag across corners.
5. Choose **Water** and click all four corners of tile 44.

Tag each corner by what the art shows there. To check a tile, hover it: the tooltip lists its terrain, for example "top-left Grass, top-right Dirt, ...". Under **Selected tile** in the properties column, the circles around the enlarged tile show the same tags as numbers (0 is no terrain, 1 is the first terrain, and so on).

### Why tags tint the tiles

Every tagged corner is filled with a see-through layer of its terrain colour, so the tiles take on that colour while **Tag terrain** is ticked. A light colour keeps the art readable. A dark colour darkens the tiles, and its outline disappears against dark art.

![The grass and dirt block tagged with Dirt set to a dark brown, #5A3214 (left), and to the light brown #E8A050 (right)](../../images/editor/tut-tilemap/dirt-colour-compare.png)

Nothing has happened to the PNG; the tint is only drawn in the editor. If tiles look too dark or a tag is hard to see, change that terrain's colour as in step 13. The tags stay as they are.

## 15. Tag the rest from the art, check coverage and save

Scroll down to **Coverage** in the properties column. It counts the corner combinations painting can ask for: with three terrains, all 81. After step 14 it reads "17 of 81 combinations have a tile." Each missing combination is drawn as a small swatch in the terrain colours; hover one to read which corners it needs.

![Coverage after tagging by hand: 17 of 81 combinations, and a swatch in the terrain colours for each missing one](../../images/editor/tut-tilemap/coverage-missing.png)

Tagging the other 64 tiles by hand works the same way, but **Detect from art** can do it in one go. It compares each corner of a tile with the representative tile of every terrain and picks the closest colour.

1. Untick **Tag terrain**.
2. Drag across the atlas from tile 1 to tile 84 (the last tile of the seventh row), so all terrain tiles are selected and the props are not.
3. Under **Detect from art**, click **Detect Tags From Art**. The editor reports "Tagged 84 of 84 selected tiles".
4. Tick **Tag terrain** and check the result on the atlas.

![All 84 terrain tiles tagged: green corners are Grass, brown corners are Dirt, pale blue corners are Water; the props row stays untagged](../../images/editor/tut-tilemap/tag-all.png)

Coverage now reads "Every combination has a tile." That means the terrain brush can always find a tile, wherever grass, dirt and water meet.

![Coverage: every combination has a tile, and Detect from art reports 84 tagged tiles](../../images/editor/tut-tilemap/coverage.png)

Detection replaces the tags of the selected tiles, including the ones you tagged by hand. If a tile came out wrong, fix it by hand; **Undo Detection** puts all the old tags back.

### Fix or remove a tag

- **To remove a tag**, right-click the corner (or right-drag across several corners) with **Tag terrain** ticked. The fill goes away, the tooltip calls that corner "No terrain", and Coverage counts the combination that is now missing. Choosing **0: No terrain** as the **Tag color** and left-clicking does the same.
- **To put a tag back**, choose its terrain in **Tag color** and left-click the corner.
- **To see the plain art without removing tags**, untick **Tag terrain**. The tags stay in the tileset; only the overlay is hidden.

![Left: the top-left corner of tile 2 untagged with a right-click. Right: Tag terrain unticked, so the atlas shows the plain art](../../images/editor/tut-tilemap/untag-corner.png)

Choose **File > Save Tileset**. The terrain set, its colours and all tags are stored in `meadow.tileset.json`. The PNG is not changed.

## 16. Paint the pond and the path

Move **Tilesets** back to the right-hand dock (its **+** > **Tilesets**), drag the divider above the bottom dock down again and click **Fit Map**.

1. In **Layers**, click **Ground** to make it the target. Terrain painting changes the tiles of the target layer, so it must be the layer that holds the grass.
2. Make sure **Paint: on** is shown in the viewport toolbar and **Pencil** is the tool.
3. Open the brush dropdown (it reads **Tiles**), point at **Ground** and choose **Water**.

![The brush dropdown: Tiles, Solid, Walkable, Inherit and the Ground terrain set with No terrain, Grass, Dirt and Water, each with its colour](../../images/editor/tut-tilemap/brush-menu.png)

4. Drag across the middle of the map, row by row, to paint a pond about eight cells wide and six high. The dropdown now reads **Terrain**, with **Ground / Water** beside it.

![A pond painted with the Water terrain brush: the shore tiles were chosen automatically](../../images/editor/tut-tilemap/terrain-pond.png)

5. Choose **Ground > Dirt** in the dropdown.
6. Drag a path along a row below the pond from the left edge, then up to the top edge. Finally drag a short branch from the path up to the bottom of the pond.

![A dirt path across the meadow with a branch that runs into the pond](../../images/editor/tut-tilemap/terrain-path.png)

Zoom in where the branch meets the pond. Grass meets dirt along the path, grass meets water around the pond, and dirt meets water where the branch ends, with tiles from the bottom three terrain rows where all three come together.

![Close-up: grass to dirt, grass to water and dirt to water transitions where the path reaches the pond](../../images/editor/tut-tilemap/terrain-closeup.png)

Each dab sets the four corners of the cell under the pointer to the chosen terrain, then replaces that cell and its eight neighbours with the tiles whose corners match. That is why the pond gets a smooth shore even though you only chose "Water". The terrain colours do not appear on the map; they are only there to tag the tileset.

Choose **Ground > Grass** in the dropdown to paint grass back over water or dirt, or **No terrain (transition eraser)** to remove terrain while keeping the neighbours consistent. Choosing a tile in **Tilesets**, or **Tiles** in the dropdown, leaves terrain mode.

In **Tilesets**, **Paint Map With This Terrain** selects the brush for the terrain chosen in **Tag color**. Tag changes apply to that brush at once, so you can tag, paint and tag again before you save.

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
| Two terrains show the same colour in the atlas. | A colour was changed by hand to match another one. Give each terrain its own colour (step 13). |
| The colour you picked went to the wrong terrain. | The swatch edits the terrain chosen in **Tag color**. Check **Terrain name** before you click the swatch, and set the other terrain's colour back. |
| Tags on some tiles are hard to see. | The terrain colour is too close to the art under it, such as a deep blue on water. Choose a lighter colour (step 13). |
| Tiles look dark in the atlas. | That is the tag tint of a dark terrain colour. See step 14. |
| **Detect Tags From Art** gives corners the wrong terrain. | A **Representative tile** points at the wrong tile. Fix it (step 12), then detect again. |
| The terrain brush paints nothing and the viewport names missing corners, for example "top-left Grass, top-right Dirt". | No tile is tagged with that combination. Tag one (see **Coverage**), or fix a mistagged tile. |
| Painting terrain on an empty layer fails. | The cells there have no terrain, so a transition to "no terrain" is needed. Paint terrain on the layer that holds the base terrain (here **Ground**), or tick **Count edges against unpainted cells** in **Coverage** to see which tiles are missing. |
| The pond or path tiles look wrong. | A corner was tagged with the wrong terrain. Hover the tiles to check their tags against the art. |
| <kbd>B</kbd> or <kbd>G</kbd> does not change the tool. | The keyboard goes to the panel you clicked last. Click the tool in the viewport toolbar instead. |
| Painting does nothing on a layer. | The layer is hidden in **Layers** or **Locked for painting**. The viewport says which. |
| Collision still blocks after you untick `solid`. | A **Solid** override is painted on the cell. Paint **Inherit** over it. |

## Next steps

- Put a character on this map and walk it around: [Top-down scene from scratch](top-down-scene.md).
- All tileset controls are listed in [Tilesets](../tilesets.md).
- To redraw the atlas, or to change its colours, run `python docs/site/make_terrain_art.py` from the SDK folder. It draws `meadow.png` from code and needs Pillow.
