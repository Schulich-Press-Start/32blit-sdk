---
title: Tilesets
order: 50
summary: Import an atlas PNG as a tileset, set tile properties and tile animations, and author terrain sets for automatic transitions.
---

A tileset is a `.tileset.json` file that points at one PNG atlas and describes its tiles: the tile size, named properties such as `solid`, tile animations and terrain sets. Maps store tile numbers; the tileset says what those numbers look like and mean.

For a guided walk through every step, see the [Tilemaps and terrain tutorial](tutorials/tilemap-terrain.md).

## Open the Tilesets panel

- Click a `.tileset.json` in **Project Files**.
- Or open the panel with a dock's **+** > **Tilesets**. When the active map uses a tileset, that tileset opens in **Tilesets** by itself and its tab cannot be closed while the map is open.

## Import a PNG

Click **+** in **Tilesets**. In **Import Tileset PNG**:

| Field | Meaning |
| --- | --- |
| **Project PNG** | A PNG already in the project. |
| **Browse for PNG...** | (Windows) Choose a PNG outside the project. It is copied next to the tileset; **Project PNG copy path** changes where. |
| **Name and path** | Project-relative path of the new tileset. `.tileset.json` is added. The default folder is `assets/tileset`. |
| **Tile size (px)** | Square tile edge. The PNG's width and height must be whole multiples of it. |

**Import** writes the tileset and opens it. It never replaces an existing file.

![A tileset tab: atlas on the left, properties on the right](../images/editor/tut-tilemap/tileset-opened.png)

## The atlas

The atlas shows the PNG as a grid. Tile numbers start at 1 in the top-left and go left to right, then down. Tile 0 means an empty map cell.

- Hover a tile to see its number, column, row, properties and terrain tags.
- Click a tile to select it. If the tileset belongs to the active map and **Paint** is on, it also becomes the brush. Drag across several tiles to make a multi-tile stamp.
- **Eraser** (shown only for the active map's tileset) selects the erase brush.
- **Zoom** sets the atlas zoom from 1x to 8x. <kbd>Ctrl</kbd>+wheel over the atlas also zooms.
- When the tileset is not the active map's tileset, the panel says "Editing tileset only".

Drag the bar between the atlas and the properties to resize them.

## Settings

**Settings** opens a popup with:

- **Tile size (px)**: changes the grid after you save.
- **Transparent RGB (optional)**: a hex colour, such as `FF00FF`, that is drawn as transparent.
- **Tileset Properties**: the list of property names. Type a name in **New property name** and click **Add Property**. **Delete** removes a property from every tile after a confirmation that says how many tiles use it.

![Tileset Settings](../images/editor/tut-tilemap/tileset-settings.png)

## Tile properties

The properties column starts with **Tile N properties** and one checkbox per property. Tick a box to give the selected tile that property; untick it to clear it. Unticked properties are not written to the file.

Properties are data for your game. The SDK's movement and collision helpers read `solid` by default (see [[GameScene::move_against_tiles]]); other names, such as `water` or `ladder`, mean whatever your code decides. In a map, a cell's collision can also be forced with the **Solid**, **Walkable** and **Inherit** brushes; see [Solidity](scene-viewport.md#solidity).

## Tile animation

Under **Tile Animation**, select the first tile of the animation, type a name and click **Add Animation**. The animation starts with that tile for 100 ms.

- Select a frame in the list, then set **Frame tile ID** and **Duration (ms)**.
- **Add Frame** copies the selected frame; **Up**, **Down** and **Remove Frame** reorder or delete.
- **Rename Animation** and **Remove Animation** act on the animation of the selected tile.

The preview beside the name plays the animation. Maps show it after the tileset is saved.

## Terrain sets

A terrain set lets the map brush choose transition tiles for you. It lives under **Terrain / Wang Sets** in the properties column.

| Control | Action |
| --- | --- |
| Set name box, **Create Set** | Adds a set and turns on **Tag terrain**. |
| Set picker, **Rename Set**, **Delete Set** | Choose, rename or delete a set. Deleting asks first and does not change map art. |
| **Tags** | **Corner** (4 corners), **Edge** (4 edges, for roads) or **Mixed (edges + corners)**. Changing the kind clears tags that the new kind does not use. |
| **Tag color** | The terrain that atlas clicks assign. **0: No terrain** clears. |
| **New terrain name**, **Add Terrain Color** | Adds a terrain to the set. |
| **Terrain name**, **Terrain color** | Rename the chosen terrain and set its editor colour. New terrains all start green. |
| **Representative tile**, **Use Selected Tile** | A tile that shows this terrain alone. Used by **Detect from art**. |
| **Remove Color** | Removes the terrain and clears its tags. |
| **Paint Map With This Terrain** | Makes this set and **Tag color** the active map's brush. |

### Tag tiles on the atlas

With **Tag terrain** ticked, a click on the atlas labels part of a tile with the **Tag color** instead of selecting it. A white outline shows the part under the pointer:

- **Corner** sets: the four quarters of the tile are its four corners.
- **Edge** sets: the four triangles that meet in the centre are its edges.
- **Mixed** sets: a 3 x 3 grid; the outer eight squares are the corners and edges.

Left-click or drag to assign, right-click or right-drag to clear.

Every tagged part is tinted with its terrain colour and outlined; outlines join where neighbouring parts share a terrain. A dark terrain colour makes tagged tiles look darker. Untick **Tag terrain** to hide the tint without removing tags.

![Tagged corner tiles: grass corners in green, dirt corners in brown, water corners in pale blue](../images/editor/tut-tilemap/tag-all.png)

### Coverage

**Coverage** counts the tag combinations that painting can need and shows each missing one as a swatch. Hover a swatch to read it; click it to give the selected tile those tags. **Count edges against unpainted cells** also counts transitions to empty cells, which you need when you paint terrain onto blank cells. Sets with very many combinations only show how many tiles are tagged.

### Detect from art

Give each terrain a **Representative tile**, untick **Tag terrain**, drag across a block of transition tiles and click **Detect Tags From Art**. Each corner and edge takes the terrain whose representative tile has the closest average colour; mostly transparent areas get no terrain. It replaces the tags of the selected tiles in this set. **Undo Detection** restores the tags from before the last detection.

### Selected tile

**Selected tile** shows the selected tile enlarged, with a circle for each corner or edge. The number in a circle is its terrain (0 is none). Click a circle to assign the **Tag color**, right-click to clear. **Fill Active Tags** sets every part to the **Tag color**; **Unassign Tile** removes the tile from the set.

## Save, revert and undo

- **File > Save Tileset** writes the `.tileset.json`. The PNG is never changed.
- **File > Revert Tileset...** reloads it after asking.
- **Edit > Undo** and **Edit > Redo** in Tilesets undo tile animation duration changes and terrain edits: tags, sets, terrain names, colours and representative tiles. One drag across the atlas with **Tag terrain** on is one step.

A tab with unsaved changes shows a dot. Closing it asks whether to save or discard the changes first.

## Tilesets the panel cannot edit

A tileset with several pages, per-tile images, non-square tiles, spacing or a margin (usually one imported from Tiled) opens as its full JSON text with **Validate and save native tileset**. Paint with its tiles from **Scene Viewport > View options... > Native tiles / image collections**.
