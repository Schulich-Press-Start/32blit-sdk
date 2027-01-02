---
title: Make a 2.5D game
order: 105
group: 3D games
summary: Use a flat (orthographic) camera for side-scrollers, top-down and isometric games with 3D models, with the angles, sizes and limits to know.
---

A normal camera makes distant things smaller. A **flat** camera, also called orthographic, keeps every size the same. With it a 3D scene can look like a 2D game: a side-scroller, a map seen from above, or an isometric town.

## Set up the camera

1. Select the entity with the scene's `Camera3D`.
2. Set `projection` to **Flat**.
3. Set `view_height` to the metres you want to see between the top and the bottom of the screen.
4. Turn and place the camera with `Transform3D`, using the table below.

| View | Rotation XYZ (degrees) | What you see |
| --- | --- | --- |
| Side view | 0, 0, 0 | X goes right and Y goes up. |
| From above | -90, 0, 0 | X goes right and -Z goes up. |
| Isometric, pixel-art lines | -30, 45, 0 | Lines along X and Z rise one pixel for every two to the side. |
| True isometric | -35.26, 45, 0 | X, Y and Z are equally long. |

Distance does not change the size of anything. Put the camera far enough away that nothing is cut off in front, for example 30 metres, and keep `far_plane` behind the last thing you want to see.

In the editor, **Flat view** in the 3D toolbar shows the same kind of picture while you build. Click an end of the corner axes for an exact view from the side or from above. This changes only your view, not the saved camera.

## Choose a size that fits your pixels

With a picture of 240 rows, one metre is `240 / view_height` pixels:

| `view_height` | Pixels per metre |
| --- | --- |
| 7.5 | 32 |
| 10 | 24 |
| 15 | 16 |

A sprite drawn for 32 pixels per metre then shows each of its pixels once at a `view_height` of 7.5. Use a whole number of pixels per metre for clean pixel art. Your game's rows are listed in [Resolution](resolution.md).

`pixel_snap` is on by default. It moves the camera in whole pixels, so that walls and textures do not shimmer while it follows someone.

## Follow the player

Add a `CameraRig3D` to the camera, choose the player as its `target`, and set `mode` to **ThirdPersonOrbit**. Write the angles into `yaw` and `pitch` instead of the camera's rotation: 0 and 0 for a side view, 45 and -30 for an isometric one. For a view from above, set `min_pitch` and `pitch` to -90. `orbit_distance` only decides what is cut off in front.

The rig keeps the player steady on the screen while the level moves by whole pixels. If your own code moves the camera after the player, the player can shake by up to a pixel. Use the rig then, or switch `pixel_snap` off.

In an isometric view, turn the input by the camera's `yaw`, so that up on the D-pad is up on the screen:

```cpp
#include "three_d.hpp"
#include <cmath>

// Turns input (right, up on the screen) into a direction on the ground.
sdk::Vec3D walk_direction(float right, float up, float yaw_degrees) {
  const float yaw = yaw_degrees * 0.01745329f;
  return {std::cos(yaw) * right - std::sin(yaw) * up, 0, -std::sin(yaw) * right - std::cos(yaw) * up};
}
```

## What is different

- **Sky:** it is a backdrop, seen through a lens of `fov` degrees. It does not move when the camera moves. Turn the camera up a little to see more of it, or use a smaller `fov` for larger clouds.
- **Fog:** it gathers evenly with distance. Halfway between `start` and `end` there is less fog than in a perspective view, so start it nearer.
- **Rain and snow:** they fall in front of everything.
- **Particles and water:** they are not drawn with a flat camera yet.
- **Rooms:** a `Zone3D` is hidden only while it is outside the view. Closed doors hide nothing.
- **Distance meshes:** a `Lod3D` uses one level for the whole scene, the one for a distance of 0.87 times `view_height`.
- **Lamps:** the four nearest to the middle of the screen win, however far away the camera stands.
- **Sounds:** they get quieter with the distance from the middle of the screen.
- **First person:** use a perspective camera for it.
- **Decals:** they can flicker when `far_plane` is more than 300 metres away.
- **Frame modes:** [Always and Adaptive](3d-reprojection.md) draw a flat camera directly, as **Off** does. **Overlap** works as usual.

## What it costs

About as much as a perspective camera. On a Miyoo Mini Plus with two render threads, one frame took:

| Scene | Flat | Perspective |
| --- | --- | --- |
| 64 textured cubes | 2.7 ms | 3.2 ms |
| 512 textured cubes | 17.2 ms | 18.2 ms |
| 125 cubes, pixel-art filter | 9.0 ms | 9.2 ms |
| 125 cubes without a texture | 3.7 ms | 2.4 ms |

The two cameras see different sides of the cubes, so small differences mean little. Textures are exact with the cheaper affine mapping, whatever `texture_mapping` says.
