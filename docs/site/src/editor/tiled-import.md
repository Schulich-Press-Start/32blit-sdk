---
title: Tiled import
order: 55
summary: Convert a Tiled map (.tmx or .tmj) into native scene, map and tileset files once, then edit or play them.
---

The desktop editor can convert a map made in [Tiled](https://www.mapeditor.org/) into native SDK files. The conversion is one way: it never changes the Tiled files, and there is no export back to Tiled.

## Before you import

- Copy the `.tmx` or `.tmj` file and everything it uses (tilesets, images, templates) into the project. The converter only reads files inside the project.
- Save or discard all open edits. **File > Import > Tiled Map...** is disabled while anything is unsaved.
- The converter is the SDK's Python tool (`tools/blit-tools/blit_tools.py`), the same one `blit import` runs, so you need Python and the SDK folder.

## Import

Choose **File > Import > Tiled Map...** and fill in:

| Field | Meaning |
| --- | --- |
| **Source** | Project-relative path of the map, for example `maps/level.tmj`. |
| **SDK folder** | The 32blit SDK folder that holds `tools/blit-tools`. |
| **Python executable** | The Python to run the converter with. |
| **Tiled renderer (optional)** | Path to Tiled's `tmxrasterizer`. Only needed when the map has text or SVG images; leave it empty to look for an installed Tiled. |
| **I acknowledge local font resolution; I will inspect baked text** | Required when the map has text objects. Text is drawn into PNGs with this computer's fonts, which may differ from the ones you used in Tiled. |

Click **Convert and open native scene**. The dialog shows "Converting... keep this editor open." and then the converter's messages. The converted scene opens in **Scene Viewport** by itself. Click **Close** to look at it.

The converter checks everything before writing, refuses paths outside the project, and never overwrites files you have edited since an earlier import.

## What you get

A native scene, map, tilesets and PNGs. Orthogonal, isometric, staggered, hexagonal and oblique maps are supported, with several tilesets, image collections, flipped and rotated tiles, tile animations, and tile, image, object and group layers. Custom properties from Tiled are kept.

- Tile layers can be painted like any other map; image, object and group layers are listed in **Layers** but cannot be painted.
- Tilesets that the [Tilesets](tilesets.md) form cannot show (several pages, per-tile images, non-square tiles, spacing or margins) open as JSON text. Paint with their tiles from **View options... > Native tiles / image collections**.

If you paint and save a converted map, a later import refuses to overwrite it, and the viewport warns about this. To keep an independent copy, copy the files with **Project Files** and edit the copy.

The browser editor cannot run the converter. Convert on the desktop, then open the converted files in the browser through a project ZIP.
