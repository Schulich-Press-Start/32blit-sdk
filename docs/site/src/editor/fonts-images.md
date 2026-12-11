---
title: Fonts and images
order: 70
summary: View PNGs, preview bitmap fonts, and import a PNG sheet as a packed .font file.
---

## Images

Click a PNG in **Project Files** to open it in **Images**. The panel is read-only and shows the path and size of the image.

| Control | Action |
| --- | --- |
| **Fit** | Fit the whole image in the panel. |
| **1:1** | One image pixel per screen pixel. |
| **-**, **+**, zoom slider | Zoom from 0.125x to 16x. |

Use the scrollbars to move around an enlarged image. Pixels are drawn sharp, without smoothing.

## Preview a font

Click a `.font` file in **Project Files**. **Fonts** shows the cell size and line spacing, a **Sample text** box drawn in the font, and a grid of the glyphs for ASCII 32 to 127. Hover a glyph to see its character code and width. Editing the sample does not change the font.

## Import a font from a PNG sheet

Draw the glyphs in a PNG first:

- One fixed-size frame per character, left to right and then top to bottom, from space (32) to DEL (127). Keep a frame for every code, even if it is blank.
- Transparent background. Pixels with alpha 128 or more become ink; colour is ignored.
- At most 2048 x 2048 pixels.

Put the PNG in the project, then choose **File > Import > Font...** (or **+** in **Fonts**):

| Field | Meaning |
| --- | --- |
| **PNG sheet** | The project PNG. |
| **Frame width / height** | Size of one glyph frame, 1 to 255 pixels. |
| **Sheet gap X / Y** | Pixels between frames. There is no outer margin. |
| **Glyph spacing** | Extra pixels after each glyph. Frame width plus spacing must be at most 255. |
| **Line spacing** | Extra pixels after each line, 0 to 255. |
| Name and path | Where to write the `.font`; by default `assets/font/<png name>.font`. |

The dialog shows how many cells it found, or what is wrong with the grid. Only the first 96 cells are used. Click **Create** to write the font. It never overwrites a file and does not change the PNG.

To use the font in a menu, choose it in the **Font** picker of a [UI layout](ui-layouts.md). Game code can also load it with the SDK's font functions.
