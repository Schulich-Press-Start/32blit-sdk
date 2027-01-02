---
title: Math and types
order: 50
summary: Point, Rect, Size, Vec2, Vec3, matrices and geometry helpers.
---

These are the small value types that every other module uses. They are cheap to copy, so pass them by value. Include `32blit.hpp`.

| Type | Holds | Use it for |
| --- | --- | --- |
| [[Point]] | `x`, `y` as whole numbers | Pixels and map cells |
| [[Size]] | `w`, `h` as whole numbers | The size of a screen, an image or a map |
| [[Rect]] | `x`, `y`, `w`, `h` as whole numbers | A part of the screen or of a sprite sheet |
| [[Vec2]] | `x`, `y` as `float` | Positions and speeds that move by less than a pixel |
| [[Vec3]] | `x`, `y`, `z` as `float` | 3D maths in the engine. The 3D renderer has its own [[sdk::Vec3D]]. |
| [[Mat3]] | A 3 by 3 matrix | Turning, moving and scaling 2D points |
| [[Mat4]] | A 4 by 4 matrix | The same in 3D |
| [[Map]] | Tile layers and their projection | Maps; a scene game gets one from [Game scene](game_scene.md) |

## Points and vectors

Keep a moving position in a `Vec2` and turn it into a `Point` only to draw it. A `Point` drops everything after the decimal point, so a slow object stored in a `Point` never moves.

```cpp
blit::Vec2 position(20.0f, 100.0f);
blit::Vec2 speed(30.0f, 0.0f); // pixels per second

void update(uint32_t time) {
  const float step_seconds = blit::update_interval_ms / 1000.0f;
  position += speed * step_seconds;
}

void render(uint32_t time) {
  blit::screen.pen = blit::Pen(255, 255, 255);
  blit::screen.circle(blit::Point(position), 4);
}
```

You can add and subtract points and vectors and multiply them by a number. [[Vec2::length]] gives the distance from 0, 0. [[Vec2::normalize]] makes the length 1 and keeps the direction; do not call it on a vector of length 0.

## Rectangles

The left and top edges belong to a [[Rect]], the right and bottom edges do not: `Rect(0, 0, 8, 8)` covers the pixels 0 to 7. [[Rect::contains]] with a point follows that rule.

```cpp
bool pointer_over(blit::Rect button) {
  return button.contains(blit::Point(blit::pointer.position));
}
```

- [[Rect::intersection]] gives the shared part of two rectangles; ask its `empty()` whether there is one.
- [[Rect::intersects]] is also true for rectangles that only touch along an edge. For game rules use [[sdk::overlaps]] with boxes, which needs a real overlap.
- [[Rect::inflate]] and [[Rect::deflate]] grow and shrink a rectangle on every side. [[Rect::center]] gives its middle.

## Matrices

Build a matrix from [[Mat3::translation]], [[Mat3::rotation]] and [[Mat3::scale]] and multiply them. The last one in the product happens first. This turns a point around a centre; the angle is in radians:

```cpp
blit::Vec2 turn_around(blit::Vec2 point, blit::Vec2 centre, float angle) {
  const blit::Mat3 turn = blit::Mat3::translation(centre) * blit::Mat3::rotation(angle) * blit::Mat3::translation(-centre);
  return point * turn;
}
```
