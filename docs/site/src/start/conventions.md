---
title: SDK conventions
order: 40
summary: Naming, ownership, error handling and allocation rules used across the SDK.
---

The SDK's headers follow a small set of rules. Knowing them tells you how an unfamiliar call behaves before you read its page.

## Namespaces and headers

| Namespace | Contents | Include |
| --- | --- | --- |
| `blit` | The engine: game loop, input, drawing, audio, files, math types | `32blit.hpp` |
| `sdk` | The World (entities and components) and the Game scene player built on it | One header per feature, such as `game_scene.hpp`, `door_tracker.hpp` or `input_actions.hpp` |

`game_scene.hpp` includes `32blit.hpp` and the World headers it uses. Other `sdk` features each have their own header; the page for each class names it. Names are `snake_case` for functions and variables and `PascalCase` for types.

## Units

| Quantity | Unit |
| --- | --- |
| Time | Milliseconds (`uint32_t`). Clocks wrap after about 49 days, so compare times by unsigned subtraction. |
| Positions and sizes in a scene | World pixels as `float`; x grows to the right and y grows down |
| Map cells | Whole numbers (`blit::Point`); cell (0, 0) is the top-left cell of a finite map |
| 2D rotation | Radians |
| Speeds | Pixels per second in your data; multiply by `blit::update_interval_ms / 1000.0f` for one update |
| Colours | `blit::Pen` with red, green, blue and alpha from 0 to 255 |

[Game loop and units](game-loop.md) explains the timing in detail.

## Handles, not pointers

- An `sdk::Entity` is a handle. Only the `World` that created it accepts it, and it stops working when the entity is destroyed, even if the slot is reused. Never save one to a file.
- A component pointer from `world.get<T>()` stays valid only until that component pool changes (a component of the same type is added or removed, or the scene reloads). Look components up again each update instead of keeping pointers.
- `GameScene::position(name)` and `GameScene::collider(name)` follow the same rule: call them when you need the value.

## Errors

Calls a game makes during play report failure through their result, not exceptions: they return `bool` (or an empty handle or `nullptr`) and leave the previous state unchanged on failure. Lower-level preparation code used by tools and custom loaders, such as `sdk::ProjectAssets`, can throw instead (`sdk::ProjectAssetError`).

- Loaders such as `Vfx::load`, `AudioCues::load`, `UiScreen::load` and `InputActions::load` log one line with the reason and keep the previous content. Classes with a `last_error()` also keep the reason there.
- Scene loads report a `sdk::SceneError` with the file, line and message. `GameScene::last_error()` returns the most recent one.
- A failed scene load or travel keeps the current scene running.

Check the result of calls that can fail, and decide in your game what to show the player.

## Allocation and loading

Loading happens at known points: `GameScene::open()`, `travel()`, `cross_map()`, and the `load()` of each asset class. These read files, decode images and reserve memory. `update()` and `draw()` calls do not read files, and most of them do not allocate. So:

- Load and prepare assets in `init()` or in your scene-loaded callback, not every frame.
- Size fixed workspaces once, for example `GridNavigation::resize()` after each load.
- Choose capacities up front: the `GameScene` entity budget (256 by default), each `ComponentPool` capacity, and `GameScene::EffectLimits`.

## Fixed-size text fields

Components are plain structs that can be copied byte for byte, so text fields are fixed `char` arrays:

| Field kind | Array | Holds |
| --- | --- | --- |
| Name or short key (`Sprite::clip`, `Door::arrival`) | `char[sdk::string_field_size]` | Up to 23 bytes of UTF-8 |
| Project-relative path (`Sprite::asset`, `Door::scene`) | `char[sdk::path_field_size]` | Up to 63 bytes of UTF-8 |

Write them with `sdk::set_text`, which refuses text that does not fit instead of cutting it:

```cpp
#include "registry.hpp"

bool play_walk_clip(sdk::Sprite &sprite) {
  return sdk::set_text(sprite.clip, "walk");
}
```

## Threads

Call SDK functions from the game thread only: inside `init()`, `update()` and `render()`, and the callbacks they trigger. Nothing in the World or Game scene modules is safe to call from another thread.

## Data first

The editor writes data files and the game reads them. Prefer putting values that designers tune (speeds, positions, key bindings, effect timings) in scenes, prefabs and asset files, and keep only rules in C++. Instance values override prefab values, which override the C++ defaults of the component struct.
