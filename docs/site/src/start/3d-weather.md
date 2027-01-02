---
title: Rain, snow and lens flare
nav_title: Weather and lens flare
order: 135
group: 3D games
summary: Add rain, snow and the glare of the sun to a 3D scene in the editor, change them from code, and know what they cost and what stops them.
---

`Weather3D` lets rain or snow fall around the camera. The `lens_flare` field of `Sky3D` adds the glare you see when you look at the sun. Neither needs an image or a mesh.

## Add rain or snow

1. In **Entities**, choose **Add entity...**, type a key such as `weather` and press **Create**.
2. With the new entity selected, open **Add Component** and pick **Weather3D**. Rain appears in the 3D view at once.
3. Set the fields:

| Field | Default | What it does |
| --- | --- | --- |
| `enabled` | true | Let it rain or snow. |
| `kind` | Rain | **Rain** falls fast in streaks. **Snow** drifts down slowly. |
| `amount` | 0.5 | How heavy it is, from 0 to 1. |
| `wind_x`, `wind_z` | 0 | Sideways wind in metres per second. |

A scene can have one `Weather3D`, on the camera or on an entity without a parent. It needs no `Transform3D`: the drops are always around the camera, but they stay where they are in the world when the camera moves.

The 3D view shows a still moment. Choose **Run** or **Preview** to see the drops fall.

Rain looks best under clouds: add a `Sky3D` and set its `clouds` to 0.7 or more.

### Roofs and rooms

**A roof does not stop the rain.** A wall or roof hides the drops behind it, but the scene does not know which places are dry, so it also rains under a roof.

To keep a room dry, give it a [`Zone3D`](3d-scenes.md#zone3d-portal3d-zonemember3d) that covers the whole room, and leave its `always_visible` off. While the camera is inside that room, no weather is drawn. That also means you see no rain through the room's windows.

### Change it from code

Write the fields at any time; the next frame uses them. Add the component in the editor, with `enabled` off if the game starts dry.

```cpp
#include "game_scene.hpp"
#include "three_d_components.hpp"

// Let it snow, harder and harder as the level goes on.
void set_snow(sdk::GameScene &game, float amount) {
  sdk::Weather3D *weather = game.world.get<sdk::Weather3D>(game.world.find("weather"));
  if(weather == nullptr) {
    return;
  }
  weather->enabled = amount > 0;
  weather->kind = sdk::WeatherKind3D::Snow;
  weather->amount = amount;
}
```

## Add a lens flare

1. Select the entity with `Sky3D`, or add `Sky3D` to the camera or to an entity without a parent.
2. Set `lens_flare` to about 0.5. 0 turns it off and 1 is the strongest.
3. Turn the 3D view toward the sun. `time` and `sunset_yaw` decide where the sun is; it is easiest to see low in the sky, around a `time` of 17.

The flare follows what the player sees:

- It fades when a mesh, a cutout sprite, water or the edge of the screen covers part of the sun, and is gone when all of the sun is covered. No collider is needed.
- It fades when the sun sets, and under a grey sky (`clouds` above about 0.5). A single cloud in front of the sun does not hide it, and neither does a sprite with `blend` set to **Alpha**.
- With a [painted sky](3d-scenes.md#a-painted-sky) the flare is at the place `time` and `sunset_yaw` give, so match them to the painted sun.
- It is drawn over the finished 3D picture, after `PostFx3D`, so `exposure` and `tint` do not change it. Your HUD stays on top.

## What they cost

Measured on a Miyoo Mini Plus at 1 GHz with a 320x240 picture and two render threads, in small test scenes:

| Effect | Extra time per frame |
| --- | --- |
| Rain, `amount` 1 | about 0.6 ms |
| Snow, `amount` 1 | about 0.4 ms |
| Lens flare while the sun is visible | about 0.6 ms |
| Lens flare while the sun is hidden or off the screen | almost nothing |
| A scene without them | nothing |

A 60 Hz display gives you 16.7 ms for a whole frame. If a game is too slow, lower `amount` first. Falling drops also change the picture on every frame, so `reuse_unchanged_bands` saves nothing while it rains.

## With reprojection

Both work with [reprojection](3d-reprojection.md) without any change to your game. While frames are warped, drops are drawn after the warp, so they fall smoothly at the display rate and do not stretch with the wall behind them. The flare then follows the sun in the warped picture.
