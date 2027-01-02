---
title: Set the mood with sky, fog and weather
nav_title: Set the mood
order: 70
summary: Give a 3D scene a sky with a time of day, clouds, fog, rain and snow, and turn one courtyard into a sunset, a misty dawn, a storm and a snowy night.
---

In this tutorial you turn one courtyard into four places: a sunset, a misty morning, a rainy noon and a snowy night. You only change numbers in the inspector. There is no code.

You will need:

- The project from [Your first 3D scene](first-3d-scene.md), or any 3D scene with a floor and a directional light.

## 1. Add a sky

<!-- update after the sky panel -->

1. Open `scenes/world.scene`.
2. In **Entities**, click **Add entity...**, type `sky` as the **Key** and click **Create**.
3. Choose **Add Component > Sky3D**.

The dark background becomes a blue sky with clouds. The light on the floor changes too. While `drive_light` is on, the sky sets the direction and the colour of your `directional` light.

A scene can have one `Sky3D`. It needs no `Transform3D`.

## 2. Choose a time of day

<!-- update after the sky panel -->

`time` is the hour, from 0 to 24. Try these values and watch the sky, the floor and the crates:

| `time` | What you see |
| --- | --- |
| `7` | Early morning, pale and pink. |
| `12` | Noon. The sun is at its highest. |
| `17.2` | Just before sunset. Orange light from low in the sky. |
| `22` | Night, with a moon and stars. |

The sun rises at 6 and sets at 18. `sunset_yaw` is the direction it sets in, in degrees. At 0 that is -Z, which is straight ahead when the game starts.

Set `time` to `17.2` and turn the view until you look at the sun.

<!-- shot: tut-mood/sunset.png | The courtyard at time 17.2 with the sun in view, sky selected with the Sky3D fields open; project My World; Scene Viewport and Entities -->

## 3. Brighten or darken the light

The sky chooses the colour of the light, but you still choose how strong it is. Select `directional` and change:

- `intensity`: how bright the sun is.
- `ambient`: how bright the shade is. Raise it when dark sides are too black.

The sky multiplies both by what suits the hour, so the night stays darker than the day.

## 4. Add clouds and a lens flare

<!-- update after the sky panel -->

Select `sky`.

1. Set `clouds` to `0`, then `0.35`, then `0.9`. At 0 the sky is clear. Above about 0.5 it turns grey, and the sun gets weaker.
2. Set `cloud_speed` to `3` for a windy day. 0 holds the clouds still.
3. Set `clouds` back to `0.35` and `lens_flare` to `0.5`. Look at the sun: it glares. The glare fades when something covers the sun.

The editor view shows the clouds still. They move in the running game.

## 5. Let the day pass

<!-- update after the sky panel -->

1. Set `day_seconds` to `60`. A whole day now takes one minute.
2. Click **Run** and wait. The sun sets, the stars come out, and the light follows.

Set `day_seconds` back to `0` when you want to keep one time of day.

## 6. Add fog

1. Click **Add entity...**, type `fog` and click **Create**.
2. Choose **Add Component > Fog3D**.
3. Set `start` to `2` and `end` to `12`.

Fog begins 2 metres from the camera and hides everything at 12 metres. With `use_sky_color` on, it has the colour of the sky at the horizon, so it fits every hour. Turn that off to choose your own colour with `r`, `g` and `b`.

Use fog to make a small level look larger, or to hide where it ends.

<!-- shot: tut-mood/fog.png | The courtyard at time 7 with clouds 0.55 and fog 2 to 12, far crates fading; fog selected; project My World -->

## 7. Add rain or snow

1. Click **Add entity...**, type `weather` and click **Create**.
2. Choose **Add Component > Weather3D**. It starts to rain.
3. Set `amount` to `0.7`. The range is 0 to 1.
4. Set `wind_x` to `1`. The rain falls at an angle.
5. Open `kind` and choose **Snow**. Snow falls slowly and drifts.

The view shows one still moment. Click **Run** to see it fall.

> Note: A roof does not stop the rain. To keep a room dry, see [Roofs and rooms](../../start/3d-weather.md#roofs-and-rooms).

## 8. Four moods to copy

Each row uses the entities you made. Turn `enabled` off for a part that a mood does not use.

| Mood | `Sky3D` | `Fog3D` | `Weather3D` |
| --- | --- | --- | --- |
| Sunset | `time` 17.2, `clouds` 0.35, `lens_flare` 0.5 | off | off |
| Misty dawn | `time` 7, `clouds` 0.55, `lens_flare` 0 | `start` 2, `end` 12 | off |
| Storm | `time` 12, `clouds` 0.85 | `start` 6, `end` 30 | **Rain**, `amount` 0.7, `wind_x` 1 |
| Snowy night | `time` 22, `clouds` 0.25 | off | **Snow**, `amount` 0.6 |

Click **Run** and walk around in each one. Save the one you like.

<!-- shot: tut-mood/four-moods.png | Four running-game pictures in a 2x2 grid, one per row of the table; project My World -->

## Common mistakes

| Problem | Fix |
| --- | --- |
| The scene stops with an error after you add a second sky, fog or weather. | A scene can have one of each. Delete the extra one. |
| `Sky3D`, `Fog3D` or `Weather3D` gives an error on an entity with a parent. | Put it on the camera or on an entity without `Parent3D`. |
| The light ignores the rotation you gave it. | `drive_light` is on, so the sky aims it. Turn `drive_light` off to aim it yourself. |
| You see no fog. | `start` and `end` are larger than your level. Make them smaller. |
| It rains, but the sky is blue. | Raise `clouds` to 0.7 or more. |
| The night is too dark to play. | Raise `ambient` on the directional light. |

## Where to go next

- Next tutorial: [Lights and shadows](lights-and-shadows.md).
- Game code can change all these fields while the game runs; see [Rain, snow and lens flare](../../start/3d-weather.md#change-it-from-code).
- `PostFx3D` on the camera adds a tint, darker corners and a glow; see [Post-processing](../../start/3d-scenes.md#post-processing-the-3d-image).
