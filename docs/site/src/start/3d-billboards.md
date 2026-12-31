---
title: Sprites, billboards and world UI
nav_title: Sprites and world UI
order: 120
group: 3D games
summary: Sprite3D billboards with cutout or alpha, facing modes, animation clips and sorting; Ui3D panels in the world; and 2D UI drawn over a 3D scene.
---

A billboard is a flat, textured rectangle in the 3D world. Saved scenes have two kinds: `Sprite3D` shows a frame of an animated sprite, and `Ui3D` shows a `.ui.json` layout. Both are placed by the entity's `Transform3D`, can be parented with `Parent3D`, and are depth-tested against meshes. Games that use [[sdk::Renderer3D]] directly make billboards with [[sdk::Renderer3D::create_billboard]]; see [Billboards](../api/three_d.md#billboards).

## Sprite3D

`Sprite3D` uses the same `.sprite.json` descriptor, PNG sheet and named clips as 2D sprites, so one sprite asset can be used in 2D and 3D scenes.

| Field | Default | Meaning |
| --- | --- | --- |
| `asset` | empty | Project-relative sprite descriptor stem. Changing it needs a reload. |
| `clip` | empty | Clip to play. Empty plays the first clip. |
| `width`, `height` | 1, 1 | Size in metres. |
| `pivot_x`, `pivot_y` | 0.5, 0 | The point placed at the entity's position, as a fraction of the size. 0.5, 0 is the bottom centre, so the anchor sits at the feet. |
| `billboard` | `AxialY` | How it turns toward the camera; see [Facing](#facing). |
| `visible` | true | Draw at all. |
| `flip_x` | false | Mirror horizontally, for example to face left with a right-facing sheet. |
| `lit` | false | Apply scene lighting. Unlit sprites show their texels as they are. |
| `r`, `g`, `b` | 255 | Tint multiplied with the texels. |
| `opacity` | 255 | Overall opacity, 0 to 255. Values between 1 and 254 only have an effect with `Alpha` blending; 0 hides the sprite in either mode. |
| `blend` | `Cutout` | `Cutout` or `Alpha`; see below. |
| `alpha_cutoff` | 128 | Coverage below which `Cutout` discards a texel, 0 to 255. |
| `filter` | `Nearest` | `Nearest` or `PixelArt`; see [Texture filters](3d-materials.md#texture-filters). |
| `clip_bottom` | 0 | Fraction of the frame cut off at the bottom, 0 to 1, for a character wading in water or grass. The top, size and pivot stay where they are. |

Every field except `asset` changes on the next frame when game code writes it.

### Sprite sheets

- The sheet is a PNG or JPEG of any size up to 2048x2048. It does not need power-of-two sides: the SDK pads it with transparent pixels when it loads, without resampling or renumbering the cells.
- PNG alpha becomes an 8-bit coverage value per texel. The colour is converted to RGB565.
- Each texel costs three bytes (colour and coverage) of the renderer's resource budget, counted on the padded size.

### Cutout and alpha blending

| Blend | How it draws | Sorting |
| --- | --- | --- |
| `Cutout` (default) | Texels with coverage at least `alpha_cutoff` are drawn fully; the rest are discarded. | Writes depth like a mesh, so cutout sprites and meshes hide each other correctly in any order. |
| `Alpha` | Texels are blended by coverage times `opacity`. | Drawn after all meshes and cutouts, back to front by the distance of each billboard's centre, without writing depth. Two alpha billboards that cross, or a large one next to a small one, can sort wrongly. |

Use `Cutout` for characters, trees, grass and anything with hard edges, which is most pixel art. Use `Alpha` for soft edges, fades and glass. Fading a cutout sprite out needs `blend` set to `Alpha` first.

### Facing

| `billboard` | Behaviour | Use for |
| --- | --- | --- |
| `Fixed` | Keeps the entity's rotation, like a flat card in the world. | Signs, posters, decals on a wall. |
| `AxialY` (default) | Turns around the world Y axis to face the camera and stays upright. | Characters, trees, props. They do not lean when the camera looks down. |
| `Camera` | Always faces the camera fully. | Particles, icons, effects that should never be seen edge-on. |

The facing modes replace only the rotation; position and scale still come from `Transform3D` and its parents.

![Cutout Sprite3D lanterns: a Fixed one turned with its parent, a Camera one with Alpha blending, and an AxialY one partly hidden by a box in front of it](../images/start/3d/sprite3d-billboards.png)

For pixel art that must stay crisp, size the sprite so its frame covers a whole number of screen pixels at the usual camera distance, and use `filter` `PixelArt` when the camera moves toward or away from it.

### Animation

The scene plays the selected clip on the fixed 10 ms update, with the frame timings from the sprite asset. Rendering never advances it, and a modal menu or pause holds it.

- Writing a different name to `clip` starts that clip at its first frame. Writing the same name again does nothing, so you can set the clip every update.
- A clip name that the asset does not have makes the frame fail with "Unknown Sprite3D clip".
- Loading, travelling or restoring a scene restarts every sprite's clip.
- Motion interpolation smooths the sprite's movement but not its frames.

```cpp
#include "game_scene.hpp"
#include "three_d_components.hpp"

// Pick the walk or idle clip and face the way the character moves.
void animate_hero(sdk::GameScene &game, float velocity_x, bool moving) {
  sdk::Sprite3D *sprite = game.world.get<sdk::Sprite3D>(game.world.find("hero"));
  if(sprite == nullptr) {
    return;
  }
  if(moving) {
    sdk::set_text(sprite->clip, "walk");
  } else {
    sdk::set_text(sprite->clip, "idle");
  }
  if(velocity_x < 0) {
    sprite->flip_x = true;
  } else if(velocity_x > 0) {
    sprite->flip_x = false;
  }
}
```

### What they cost

A billboard is the most expensive object per object in the renderer: on a 1,500-triangle scene at 1 GHz, each sprite costs **363-690 microseconds**, and 64 of them measured **+289.4%** renderer process CPU. The cost is the pixels the quad covers, not the number of them: the same 64 sprites at a quarter the area are **+77.3%**, and at four times the area **+1088.6%**. Three consequences for how the options above should be read:

- **Facing mode and `lit` are free** (+0.5%, -1.3% and +0.1% - inside measurement noise). Choose `Fixed`, `AxialY` or `Camera` for behaviour, never for speed. `Alpha` over `Cutout` is about **+6%**, so the real reason to prefer `Cutout` is sorting, not frame time.
- **Set `visible` to false on anything off screen.** A hidden sprite is nearly free (hiding all 64: **-74.2%**). A sprite that is simply behind something is not: the depth test stops its pixels landing, but its corner math, frustum clipping and span setup still run, and 64 sprites hidden behind a wall still cost **+387.2%**.
- **Keep world UI small.** A `Ui3D` panel that covers much of the screen is the four-times-area case; give panels the smallest area that still reads. The full ladder is in `tools/three-d-checks/miyoo-billboards.json`, and [3D performance and pitfalls](3d-performance.md#sprites-and-world-ui) has the same numbers with their scope.

### Limits

- Billboards do not cast ground shadows. A small dark `Sprite3D` (a blob shadow) under a character is the usual substitute.
- A billboard has no thickness. Seen edge-on (with `Fixed`), it disappears.
- A collider for a sprite is a separate `Collider3D`; the picture does not collide.
- Picking with [[sdk::Scene3D::pick]] and pointer input respect the sprite's coverage, so clicks pass through transparent texels.

## Ui3D: UI panels in the world

`Ui3D` shows an existing `.ui.json` layout (the same files as menus and HUDs) on a rectangle in the world: a sign, a shop counter, a computer screen. The layout is drawn into a texture at its own pixel size and redrawn only when its focus or a press changes.

| Field | Default | Meaning |
| --- | --- | --- |
| `asset` | empty | Project-relative `.ui.json`. Changing it needs a reload. |
| `width`, `height` | 2, 1 | Size in metres. Match the layout's aspect ratio to avoid stretching. |
| `pivot_x`, `pivot_y` | 0.5, 0.5 | Anchor point as a fraction of the size. |
| `billboard` | `Fixed` | Facing, as for `Sprite3D`. |
| `visible` | true | Draw at all. |
| `interactive` | true | Accept pointer and navigation input. |
| `lit` | false | Apply scene lighting. |
| `opacity` | 255 | Overall opacity. |
| `blend` | `Alpha` | `Alpha` or `Cutout`. |
| `alpha_cutoff` | 128 | Coverage below which `Cutout` discards a texel. |

The game decides what each button does. Send the pointer with `game3d->pointer(blit::pointer)` and controller input with [[sdk::Scene3D::navigate_ui]]; both return a [[sdk::Ui3DAction]] whose `id` is the activated button, or empty. A button ID is valid until the next load. When `captured` is true the panel holds the pointer, so ignore it for gameplay.

```cpp
#include "game_scene.hpp"
#include "scene_3d_game.hpp"
#include <cstring>

void handle_panel_action(std::string_view id) {
  if(id == "open_door") {
    blit::log("door opened");
  }
}

void update_terminal(sdk::GameScene &game, sdk::GameScene3D &game3d) {
  sdk::Ui3DAction clicked = game3d.pointer(blit::pointer);
  if(!clicked.id.empty()) {
    handle_panel_action(clicked.id);
    return;
  }
  blit::Point move = blit::pressed_dpad();
  bool accept = blit::button_just_pressed(blit::Button::A);
  if(move.x == 0 && move.y == 0 && !accept) {
    return;
  }
  sdk::Error3D error = sdk::Error3D::None;
  sdk::Entity terminal = game.world.find("terminal");
  sdk::Ui3DAction pressed = game3d.scene().navigate_ui(terminal, move.x, move.y, accept, error);
  if(error == sdk::Error3D::None) {
    handle_panel_action(pressed.id);
  }
}
```

The pointer is available on the desktop simulator; handheld ports do not report one, so give every panel controller navigation as well. `examples/three-d-sprite-workshop` has a world panel driven both ways.

[[sdk::WorldUiPanel]] is the class behind `Ui3D`. A game using [[sdk::Renderer3D]] directly can load a layout into one and upload its `texture()` to a billboard.

## Decal3D: sticking a picture to a surface

`Decal3D` draws an ordinary image as a quad placed by the entity's own pose: a scorch mark on a wall, a footprint on sand, a hit spark on a crate. It is a billboard like `Sprite3D` and `Ui3D`, so it costs the same as one of those, but it never turns - the rotation you author is the orientation the quad gets, which is how one component does floors, walls and ceilings.

| Field | Default | Meaning |
| --- | --- | --- |
| `texture` | empty | Project-relative image. Changing it needs a reload. |
| `width`, `height` | 0.5, 0.5 | Size in metres. |
| `pivot_x`, `pivot_y` | 0.5, 0.5 | Anchor point as a fraction of the size. |
| `visible` | true | Draw at all. |
| `lit` | false | Apply scene lighting. Unlit decals keep the image's own colours. |
| `r`, `g`, `b` | 255 | Tint multiplied with the texels. |
| `opacity` | 255 | Overall opacity, 0 to 255. |
| `alpha_cutoff` | 128 | Coverage below which `Cutout` discards a texel, 0 to 255. |
| `blend` | `Cutout` | `Cutout` or `Alpha`, exactly as for `Sprite3D`. |
| `filter` | `Nearest` | `Nearest` or `PixelArt`; see [Texture filters](3d-materials.md#texture-filters). |
| `depth_bias` | 0.01 | Metres the quad is pushed along the entity's front, so it does not flicker against the surface it lies on. 0 to 10. |

The image's alpha channel is the decal's shape: texels below `alpha_cutoff` are not drawn at all, so a 32×32 image with a soft-edged blob in the middle marks a soft-edged blob on the wall and nothing around it. That is the same coverage rule [Cutout and alpha blending](#cutout-and-alpha-blending) describes, and the same rule [[sdk::Scene3D::pick]] uses, so a click on the empty part of the image reaches whatever is behind it. `Alpha` blending gives a fading mark, with the sorting caveats that row names.

Push a decal along its front with `depth_bias` when it shares a plane with the surface it marks - a mark at exactly the floor's height would flicker wherever the depth buffer cannot tell them apart. Raise it if the flicker stays and lower it if the mark starts floating in front of a wall the player walks past.

```cpp
#include "game_scene.hpp"
#include "three_d_components.hpp"
#include <cstring>

void stick_scorch(sdk::GameScene &game, blit::Point hit_xz, float yaw) {
  sdk::Entity mark = game.world.create();
  auto *transform = game.world.add<sdk::Transform3D>(mark);
  transform->x = float(hit_xz.x); transform->y = 0.01f; transform->z = float(hit_xz.y);
  // A half-turn around Y flips the quad's front from +z to -z, the way an author would rotate it.
  transform->rotation_y = yaw;
  auto *decal = game.world.add<sdk::Decal3D>(mark);
  std::strcpy(decal->texture, "assets/scorch.png");
  decal->width = 0.6f; decal->height = 0.6f;
}
```

A spawned decal follows the general rule in [Changing components while the game runs](3d-scenes.md#changing-components-while-the-game-runs): adding `Decal3D` to an entity that did not have it needs the scene to be reloaded or restored, because its image is loaded and its instance made when the scene is prepared. A decal that the scene already prepared can be moved, tinted, resized and hidden one field at a time while the game runs.

## 2D UI over a 3D scene

The 3D image is an ordinary RGB565 screen, so anything drawn after the 3D render lands on top of it:

- Draw text, sprites and HUD bars with the normal `blit::screen` calls after `render_or_report`.
- Scene-authored `ScreenUi` menus and HUDs draw in `game.draw_ui()`, which goes last in `render()`. A modal `ScreenUi` dims and pauses the 3D world behind it; see [Game scene](../api/game_scene.md).
- A [[sdk::UiScreen]] loaded from code draws with `draw(blit::screen)` at the same point.

```cpp
#include "game_scene.hpp"
#include "scene_3d_game.hpp"

void draw_frame(sdk::GameScene &game, sdk::GameScene3D &game3d, int coins) {
  game3d.render_or_report(blit::screen, blit::Point(8, 8));
  char text[24];
  snprintf(text, sizeof(text), "Coins %d", coins);
  blit::screen.pen = blit::Pen(255, 255, 255);
  blit::screen.text(text, blit::minimal_font, blit::Point(4, 4));
  game.draw_ui();
}
```

When a HUD layer is kept in its own RGBA surface and redrawn, clear its pixels to zero first: `Surface::clear()` blends, so a transparent pen does not erase old pixels.
