---
title: Graphics
order: 30
summary: Surface, Pen, drawing, sprites, fonts, blending and tile maps.
---

All drawing goes through a [[Surface]]. The screen is a surface ([[blit::screen]]), and so are sprite sheets and off-screen buffers. Include `32blit.hpp`.

## Pens, clipping and alpha

A surface draws shapes and text with its current [[Pen]]. A pen is an RGBA colour with straight (not premultiplied) alpha; on a paletted surface its `a` channel holds the palette index instead. Three more surface fields change every drawing call:

| Field | Effect |
| --- | --- |
| `pen` | Colour for shapes and text |
| `clip` | Only pixels inside this rectangle change |
| `alpha` | Global opacity from 0 to 255, multiplied with the pen or source alpha |
| `mask` | Optional 8-bit surface that scales opacity per pixel |

These fields stay set until you change them, so a function that changes them should put them back.

```cpp
void draw_health_bar(int health, int max_health) {
  blit::Rect bar(8, 8, 100, 6);
  blit::screen.pen = blit::Pen(40, 40, 40);
  blit::screen.rectangle(bar);

  bar.w = bar.w * health / max_health;
  blit::screen.pen = blit::Pen(220, 60, 60);
  blit::screen.rectangle(bar);
}
```

## Shapes

[[Surface::clear]] fills the clip rectangle with the pen. The other primitives are [[Surface::pixel]], [[Surface::line]], [[Surface::rectangle]], [[Surface::circle]] (filled), [[Surface::triangle]], [[Surface::polygon]], and the fast horizontal and vertical spans [[Surface::h_span]] and [[Surface::v_span]]. For panels with a border, [[draw_outline]] and [[draw_frame]] draw inside a rectangle and leave the pen unchanged.

```cpp
void draw_panel() {
  blit::Rect panel(16, 160, 288, 64);
  blit::draw_frame(blit::screen, panel, blit::Pen(255, 255, 255), blit::Pen(20, 20, 40, 220), 2);
}
```

## Text

[[Surface::text]] draws a string with a [[Font]], aligned to a point or inside a rectangle with [[TextAlign]]. Pass `true` for `variable` to use each glyph's own width. [[Surface::measure_text]] returns the size a string would take, and [[Surface::wrap_text]] inserts line breaks to fit a width. The built-in fonts are [[minimal_font]], [[fat_font]] and [[outline_font]], each in a 6x8 pixel cell.

```cpp
void draw_score(int score) {
  std::string label = "Score " + std::to_string(score);
  blit::screen.pen = blit::Pen(255, 255, 255);
  blit::screen.text(label, blit::minimal_font, blit::Point(blit::screen.bounds.w - 4, 4), true, blit::TextAlign::top_right);
}
```

Editor projects can also load packed `.font` assets with [[sdk::FontAsset]].

## Sprites and images

A sprite sheet is a surface divided into 8x8 pixel cells. Set it as the target's `sprites` field, then draw cells with [[Surface::sprite]], by index, by cell position or by a rectangle of cells. Optional arguments give an origin, a scale and a [[SpriteTransform]] (flips and rotations by 90 degrees).

[[Surface::load]] creates a surface from an image asset packed by the asset tools (or a packed or BMP file on the data root). It returns `nullptr` when the data is not a supported image. The surface is allocated on the heap and stays loaded until you delete it.

```cpp
blit::Surface *sheet = nullptr;

bool load_sheet(const uint8_t *sheet_asset) {
  sheet = blit::Surface::load(sheet_asset);
  if (sheet == nullptr) {
    blit::log(blit::LogLevel::Error, "sprite sheet did not load");
    return false;
  }
  blit::screen.sprites = sheet;
  return true;
}

void draw_player(blit::Point position, bool facing_left) {
  uint8_t transform = blit::SpriteTransform::NONE;
  if (facing_left) {
    transform = blit::SpriteTransform::HORIZONTAL;
  }
  // Cell 0 is the top-left 8x8 cell of the sheet.
  blit::screen.sprite(0, position, transform);
}
```

[[Surface::blit]] and [[Surface::stretch_blit]] copy any rectangle from another surface, with blending. Editor projects load sprite sheets described by `.sprite.json` files through the scene runtime instead; see the [Game scene](game_scene.md) module.

## Screen formats and palettes

The screen's [[PixelFormat]] depends on the port and on [[set_screen_mode]]. Most games use the default RGB (or RGB565 on some devices). A paletted screen (`ScreenMode::hires_palette`) uses one byte per pixel; set its colours with [[set_screen_palette]] and draw with `Pen(index)`.

## Lower-level helpers

- [[hsv_to_rgba]] converts hue, saturation and value to a pen.
- [[decode_jpeg_buffer]] and [[decode_jpeg_file]] decode a JPEG into RGB data that the caller frees.
- [[mode7]] draws a map layer as a perspective floor. [[world_to_screen]] gives the screen position of a world point in that view, and [[world_to_scale]] gives how many screen pixels one world pixel covers there, for drawing sprites on the floor.
- [[TileMap]] is the older power-of-two tile map. New games use the native map format in the World module.
- The blend functions in `blend.hpp` are chosen by each surface; games do not normally call them.

> Note: [[Surface::custom_blend]] and [[Surface::custom_modify]] pass your function raw bytes in each surface's pixel format. A row of `count` pixels is `count` times the surface's `pixel_stride` bytes long (3 for RGB, 4 for RGBA).
