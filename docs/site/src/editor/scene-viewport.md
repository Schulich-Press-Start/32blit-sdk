---
title: 2D Scene Viewport
order: 40
summary: Open 2D scenes and maps, move around the view, select and move entities, work with map layers, paint tiles, terrain and solidity, and preview effects.
---

**Scene Viewport** shows one tab per open scene or map. A `.scene` tab shows the scene's map with its entities on top. A `.map` tab shows only the map. Both views of the same map share edits, the unsaved state and undo history.

3D scenes open in the same panel with a different renderer; see [3D scenes](three-d.md).

![The 2D Scene Viewport with Garden Walk's main scene](../images/editor/interface-overview.png)

## Open and create scenes

- Click a `.scene` or `.map` file in **Project Files**.
- Click **+** at the end of the viewport's tab row and choose **New 2D Scene**, **New 3D Scene** or **New Tilemap**. **File > New** has the same three items.

![The + menu of the viewport tab row](../images/editor/viewport-new-menu.png)

**New Tilemap** asks for the map size in cells, a tileset and a name and path. It creates a native `.map` with an empty **Ground** layer and a `.map.json` sidecar that names the tileset. A scene uses the `.map` with the same folder and base name (for example `scenes/level.scene` and `scenes/level.map`), so give the map the scene's name to put it behind that scene.

![The New Tilemap dialog](../images/editor/new-tilemap-dialog.png)

A tab with unsaved changes shows a dot. Closing it asks whether to **Save and Close**, **Discard and Close** or **Cancel**.

## Toolbar

| Control | Action |
| --- | --- |
| **Reload** | Reads the scene, its map and its 3D files from disk again. The selected entity stays selected; the scene's Undo steps are gone. Disabled while there are unsaved changes: save, or use **File > Revert**, first. |
| **Frame** | Centres the view on the selected entity without changing the zoom. The shortcut is <kbd>F</kbd>; change it in **Shortcuts > Frame Selection**. |
| **Fit Screen** (**Fit Map** in a map tab) | Fits the game screen guide (or the whole map) into the view. |
| **View options...** | Grid, snapping, effect playback, the screen guide, the native tile palette and tile property overlays. See below. |
| **Paint: off** / **Paint: on** | Switches between moving entities and painting the map. Shown when the scene has a map. |
| Status | **Scene saved**, **Scene unsaved**, **Map saved** or **Map unsaved**. When inspector edits are pending it reads, for example, **Scene · 1 unapplied · Save blocked**. |

## Navigate the view

- Scroll the mouse wheel to zoom at the pointer.
- With **Paint: off**, drag empty space with the left button to pan.
- In either mode, drag with the middle button, or hold <kbd>Shift</kbd> and drag with the left button, to pan. Choose <kbd>Space</kbd> or <kbd>Alt</kbd> instead of <kbd>Shift</kbd> in **Shortcuts > Pan + left drag**.
- Press <kbd>F</kbd> to frame the selected entity, or click **Fit Screen**.

## Select and move entities

Each entity with a `Transform2D` has a round marker at its position, drawn over its sprite if it has one. Click a marker or a sprite to select the entity. The selection is shared with the **Entities** panel. The selected entity also shows its `BoxCollider2D` outline in orange and, for a `Camera2D`, its view frame.

Drag a selected marker to move the entity. The drag writes local `Transform2D.x` and `Transform2D.y` overrides and is one undo step. With **Snap** on, the position snaps to the grid. Entities from an included scene are read-only; hovering them says so.

![A selected entity zoomed in: the marker and the collider outline](../images/editor/viewport-selected-entity.png)

Uncheck **Entities** at the top of the **Layers** panel to hide the entity overlay, for example to see the map underneath.

## View options

![View options for a scene with a map](../images/editor/viewport-view-options.png)

| Option | Meaning |
| --- | --- |
| **Grid** | Shows a grid. With Paint on, it follows the map's cells and projection. |
| **Validate Route** | Traces a single lane from an entity named `spawn` to one named `goal` along tiles with the `path` property. Arrows show the route; an error marks the first bad cell. It uses unsaved edits and checks hidden layers too. Available when the map's tileset defines `path`. |
| **Collision shapes** | Shows the `BoxCollider2D` of every entity, not only the selected one. See [Set up collision](collision.md). |
| **Snap** | Snaps dragged and dropped entities to the grid. |
| **Play effects** | Plays the scene's particle emitters and effects in the viewport, looping finite effects. See [Effects in the viewport](#effects-in-the-viewport). |
| **Grid px** | Grid and snap size in world pixels for entities. |
| **Guide size (pixels)** | Size of the game screen guide in this tab. It starts at the size of the game's screen: 320 x 240 in a 2D project, and the 3D resolution (doubled with **Sharp text and HUD (2x)**) in a 3D project. It is a view setting only and is not saved. The game's resolution is set elsewhere ([Project Rendering](projects.md#project-rendering)). |
| **Native tiles / image collections** | The map's tile palette, with a **Tileset** picker for maps that use several tilesets, and an **Eraser**. Use it as a brush source like the Tilesets panel. |
| **Show Tile Property** | Highlights in amber every cell where a layer's tile has the chosen property, including hidden layers. **solid** also shows solidity overrides. **Off** removes the overlay. |

## Layers

**Layers** lists the layers of the active map. The header shows the map file, its saved state and the **Entities** overlay checkbox.

![The Layers panel with the Walls layer selected](../images/editor/layers-panel.png)

- The checkbox beside a layer shows or hides it in the editor only. It does not change the map.
- Click a layer's name to select it. The selected tile layer is the paint target, shown as **Paint: Walls** in the header.
- **+ Layer** adds an empty tile layer at the end and selects it.

**Layer properties** edits the selected layer. Every change is one undo step and is saved with the map:

| Property | Meaning |
| --- | --- |
| **Order** | Draw order. Lower numbers draw in front, so a canopy at `0` covers a player at `1`, with ground at `2`. |
| **Authored visible** | Whether the layer is visible in the game. |
| **Locked for painting** | Prevents painting on the layer. |
| **Opacity** | From 0 to 1. |
| **Offset XY (projected px)** | Shifts the layer. |
| **Parallax XY** | Scroll factor relative to the camera. 1 moves with the map. |
| **Tint / alpha** | Multiplies the layer's colour. Click the swatch to edit, then apply. |
| **Blend** | `normal`, `add`, `multiply`, `screen`, `overlay` and the other listed modes. |

Image, object and group layers (from imported [Tiled maps](tiled-import.md)) are listed in document order and can be selected, but only tile layers can be painted. **Advanced / retained source metadata** shows metadata kept from the source.

## Paint tiles

1. Click **Paint: off** so it reads **Paint: on**.
2. Pick a brush: click a tile in **Tilesets**, or drag across several tiles to make a multi-tile stamp. **Eraser** clears cells.
3. Click a tile layer's name in **Layers** to make it the target.
4. Click or drag in the viewport. A translucent preview shows exactly what the next click paints.

![Painting with a bush tile on the Walls layer: the Tilesets palette, the brush in the toolbar and the preview under the pointer](../images/editor/paint-tiles.png)
<!-- shot: editor/paint-tiles.png | retake with the current menu bar: painting a bush tile on the Walls layer, Tilesets palette and brush preview visible; examples/garden-walk, scenes/main.map -->

With Paint on, the toolbar adds a mode dropdown (**Tiles**, **Solid**, **Walkable**, **Inherit** and any terrain sets), the tools and the current brush:

| Tool | Key | Action |
| --- | --- | --- |
| **Pencil** | <kbd>B</kbd> | Click or drag to paint. A stamp repeats on a grid from the first cell of the stroke, so stamps never overlap. |
| **Rect** | <kbd>R</kbd> | Drag a rectangle and fill it with the brush. |
| **Fill** | <kbd>G</kbd> | Fill the connected area of matching tiles (same tile and flip) on the target layer. Filling an unbounded empty area is refused; use **Rect** instead. |
| Eraser | <kbd>E</kbd> | Select the eraser brush. |

Right-click a cell to pick its tile as the brush (from the target layer, or from the topmost visible layer if that cell is empty). Right-drag to copy a rectangle of the target layer as a stamp.

Each press, drag and release is one undo step, however many cells it changes. If painting is blocked, for example because no layer is selected, the target is hidden or locked, the viewport says why.

### Solidity

Choose **Solid**, **Walkable** or **Inherit** in the mode dropdown to paint collision overrides instead of art. **Solid** and **Walkable** force a cell; **Inherit** removes the override so the tileset's `solid` flag applies again. These brushes need no layer and do not change what is drawn. An amber overlay shows solid cells. Saving solidity changes only updates the `.map.json` sidecar.

### Terrain

Choose a terrain set and colour in the mode dropdown to paint with automatic transitions. **No terrain (transition eraser)** removes terrain while keeping neighbours consistent. Terrain sets are authored in the tileset; see [Tilesets](tilesets.md#terrain-sets) and the [Tilemaps and terrain tutorial](tutorials/tilemap-terrain.md).

A terrain dab updates the cell and its eight neighbours together. If the tileset has no tile for a required combination, nothing changes and the viewport names the missing corners and edges, for example "top-left Grass, top-right Dirt".

## Effects in the viewport

With **View options... > Play effects** on, the viewport plays every placed `Vfx2D` and `ParticleEmitter2D` whose `playing` or `emitting` field is on. Effects use the SDK's own drawing, follow the runtime layer order and loop on one shared clock. Playback is a preview only and changes nothing in the scene. See [Effects and particles](vfx.md).

## Save, revert and undo

- **File > Save** (<kbd>Ctrl</kbd>+<kbd>S</kbd>) in a viewport tab saves the scene and its map, whichever have unsaved changes. The menu names them, for example **Save Scene and Map (main.scene, main.map)**.
- Undo, Redo and Revert act on the map while Paint is on, in a `.map` tab or when you last worked in Layers, and on the scene otherwise.
- **File > Revert Scene...** or **Revert Map...** asks, then reloads the file and drops your changes.
- Scene and map edits share one undo history per scene. The map history keeps the last 20 commands.

Saving writes the `.scene` file in a standard format, so comments and custom spacing in it are not kept. If a file changed on disk since you opened it, saving refuses to overwrite it.

## Connected maps

To join the edges of two maps, add reciprocal connections to their `.map.json` sidecars in **Documents**. The viewport shows one map at a time. Use **Run** to walk across the seam in a game that calls `GameScene::cross_map`.
