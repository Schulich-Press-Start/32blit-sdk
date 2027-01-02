---
title: Materials, textures and vertex colours
nav_title: Materials and textures
order: 110
group: 3D games
summary: Material files, shiny metal, texture formats and limits, cutout, texture filters, perspective and affine mapping, vertex colours, and which material settings a game can change while it runs.
---

A mesh's colour comes from three sources multiplied together: its material (a colour and an optional texture), its optional vertex colours, and the light falling on it. This page covers each one and how a game can change them while it runs.

## Material files

A material is a `.material.json` file (version 1):

```json
{
  "version": 1,
  "color": [255, 220, 180],
  "texture": "assets/textures/brick.png"
}
```

- `color` is the diffuse colour, `[r, g, b]` with 0 to 255 per channel. Without it the colour is white.
- `texture` is an optional project-relative PNG or JPEG. Without it the material is untextured and shows its colour.
- The colour multiplies the texture: white leaves the texture unchanged, `[255, 128, 128]` tints it red.
- Four more optional fields make it [shiny](#shiny-metal).

Each primitive (submesh) of a `.mesh.json` names its own material. `MeshRenderer3D.material`, when set, replaces the material of every primitive of that mesh. Model import writes one material per source material; see [Meshes and model import](../editor/meshes-import.md). The editor edits materials in **Documents**; see [Materials](../editor/three-d.md#materials).

## Textures

| Rule | Detail |
| --- | --- |
| File formats | PNG and JPEG. Other formats fail to load; on import they become untextured with a message. |
| Size | Width and height must each be a power of two (1, 2, 4 ... 2048), at most 2048x2048. Non-square sizes such as 256x64 are fine. |
| Transparency | PNG alpha becomes cutout coverage. Samples below 128 are skipped; black with opaque alpha is still visible. |
| Colour depth | Converted to RGB565 when loaded, so 24-bit colours are rounded to 5, 6 and 5 bits. Smooth gradients can show bands. |
| Wrapping | Texture coordinates outside 0 to 1 repeat the texture. There is no clamp mode for meshes. |
| Memory | Two bytes per texel in the renderer's resource budget: a 256x256 texture is 128 KiB. |

A large texture on a small or distant face is sampled sparsely and shimmers as the camera moves. Size textures for how big they appear on screen, not larger. Where one surface is both close and far away, as the ground is, turn on [mipmaps](#mipmaps).

Oversizing costs memory outright and frame time mildly. Measured on a Miyoo Mini Plus at 1 GHz with 1,500 textured triangles, a texture 4x larger than it appears is **+0.6%** renderer process CPU, 16x larger **+2.1%**, and 64x larger **+7.2%**; the penalty is the same under affine mapping and under the `PixelArt` filter. The capacity cost is harsher and immediate: 2 bytes per texel against `Config3D::resource_budget_bytes`, so a 4 MiB budget holds 2,048 textures at 32x32 and only 32 at 256x256. Size down for capacity and for the shimmer; the frame time is a smaller part of the reason than it looks.

If you pack several images into one atlas texture, leave padding around each image, or inset the UVs by half a texel. Filtering near a UV edge reads the neighbouring texels, and the texture repeats across its own edges.

### Mipmaps

Mipmaps are smaller copies of a texture. With them, a mesh samples the copy that fits its size on screen, so distant ground stops shimmering.

Turn them on in the editor with **File > Project Rendering > Smooth distant textures (mipmaps)**. The 3D view shows the result at once. The game uses it the next time it starts, because the copies are made when the 3D part starts. You need no code for this. A new 3D project starts with it on.

Code can choose too:

```cpp
#include "scene_3d.hpp"

sdk::Scene3DConfig make_config() {
  sdk::Scene3DConfig config;
  config.renderer.mipmaps = true;
  return config;
}
```

[Budgets](3d-scenes.md#budgets) shows how to create the scene with your own settings.

The project's setting, `mipmaps` in `blit-project.json`, wins over the code. To let your code decide, delete that line from the file. Without the line and without code, mipmaps are off.

Turn them on when fine textures, such as gravel, grass or bricks, are seen far away or at a low angle while the camera moves. Leave them off when most surfaces are close: a texture that is enlarged on screen looks the same with and without them. They do not stop the uneven texel edges of `Nearest` up close; that is what the `PixelArt` filter is for.

| Rule | Detail |
| --- | --- |
| Frame time | Choosing a copy costs time for every textured triangle. On a Miyoo Mini Plus at 1 GHz it cost 1 to 4% in three games. Measure your own scene with the setting on and off. |
| Memory | One third more bytes per texture. The copies only use budget that is left over, and are dropped, largest first, when another resource needs the space. |
| Cutouts | Keep their solid share at every size and stop at 8 texels, so fences and leaves do not thin out. |
| `update_texture` | Rebuilds the copies on every call, without allocating. |
| Not covered | `Sprite3D` billboards always use the full-size texture. |

Known flaw: thin lines with strong contrast, such as dark mortar between bricks, fade at the distance where a smaller copy takes over, and you can see that place on a long wall. Lower contrast in the texture hides it.

In an atlas, small copies blend neighbouring images. Leave wide padding, or switch mipmaps off for that instance with `MeshRenderOptions3D::mipmaps = false` when you use `Renderer3D` directly.

### Alpha and cutout

Use an RGBA PNG for mesh leaves, fences, grass and other shapes with holes. Cutout pixels write neither color nor depth; planar shadows still use the mesh triangles. Cutout is not partial blending: for a flat effect that needs a smooth fade or a configurable cutoff, use a `Sprite3D` billboard. Imported glTF and GLB meshes use the same PNG cutout rule; they do not carry custom alpha cutoffs, material opacity or blending. See [Sprites, billboards and world UI](3d-billboards.md#cutout-and-alpha-blending).

## Texture filters

`MeshRenderer3D.filter` (and `Sprite3D.filter`) picks how texels become screen pixels.

| Filter | Look | Use for |
| --- | --- | --- |
| `Nearest` (default) | Each screen pixel takes the nearest texel. When a texture is magnified by a non-whole factor, some texel rows and columns are repeated and others are not, and which ones changes as the camera moves. | Photographic and noisy textures, distant surfaces, the lowest cost. |
| `PixelArt` | Each texel stays a solid block, and only the screen pixels that straddle a texel edge are blended. Texels keep even proportions as the object moves. | Pixel-art textures seen close up, where `Nearest` makes texels wobble in size. |

`PixelArt` reads up to four texels for a pixel on a texel edge, where `Nearest` reads one, and it is expensive: measured on a Miyoo Mini Plus at 1 GHz it costs **+67.6%** renderer process CPU on a fill-heavy scene that is already single-sided and `Flat`, and **+29.7%** on a 1,480-triangle imported model at the same options. Its share grows as the rest of the frame gets cheaper and as textured area grows, so price it on your own scene rather than assuming the smaller number. It is not a minification filter: a texture shrunk far below its size still shimmers unless [mipmaps](#mipmaps) are on.

![Two copies of a 16x16 pixel-art texture seen at an angle: Nearest on the left with uneven texel sizes, PixelArt on the right with even ones](../images/start/3d/filter-nearest-pixelart.png)

## Texture mapping: perspective or affine

`MeshRenderer3D.texture_mapping` chooses how texture coordinates follow depth.

- `Perspective` (default) computes the texture coordinate at each pixel centre, so textures stay straight on surfaces seen at an angle.
- `Affine` steps texture coordinates linearly across the screen. It skips the per-pixel perspective work, but a texture on a large face that recedes from the camera bends visibly, and the bending moves as the camera moves.

![Two road strips of two triangles each: Perspective on the left keeps the lines straight, Affine on the right bends them at the diagonal](../images/start/3d/texture-mapping.png)

Use `Perspective` for floors, walls, roads and any large face the camera gets near or sees at a low angle. `Affine` is fine for small or distant objects, faces that stay roughly parallel to the screen, and a deliberate retro look. The documented measurements do not include an affine timing, so measure the gain in your own scene before trading the look for it.

Splitting a large face into several smaller triangles reduces affine bending, at the cost of more vertices.

## Shiny metal

Gold coins, chrome trim and polished swords look like metal because they mirror what is around them. Choose what a mesh mirrors with **Reflection** in the inspector, or `MeshRenderer3D.reflection` in code:

![Chrome, gold, copper and dark steel, each on a smooth ball and on a sword](../images/start/3d/shiny-metal.png)

| Look | What it mirrors |
| --- | --- |
| `Material` | What the material file says. This is the default. |
| `None` | Nothing, even if the material is shiny. |
| `Chrome`, `Gold`, `Copper`, `DarkSteel` | A built-in picture of a bright studio, in the colours of that metal. |
| `Sky` | The colours and the sun of the scene's `Sky3D`, at every time of day. Without a `Sky3D` it is a plain bright day. Clouds and stars are left out. With a [painted sky](3d-scenes.md#a-painted-sky) it is that picture. |
| `Picture` | Your own image, named in `reflection_picture`. |

- `reflection_strength`, from 0 to 1, is how much of the surface is mirror. At 1 you see only metal. Lower it to let the mesh's own colour and texture show, for car paint or a worn blade. At 0 the mesh looks exactly as it does without a reflection.
- `reflection_r`, `reflection_g` and `reflection_b` tint what it mirrors.

**Other objects never appear in the reflection.** The picture is prepared in advance. It does move correctly when the camera or the object turns, and that movement is what makes it look real. A flat mirror on a wall is not possible this way.

### Getting a good look

- **Smooth shapes need smooth normals.** With `Gouraud` or `Unlit` lighting the reflection follows the mesh's normals, so a ball with smooth normals looks round. With `Flat`, and on hard edges, each face mirrors one direction, like a cut gem. Both look good; choose what fits the model.
- **Curved surfaces look best.** A perfectly flat face mirrors almost one colour. Give a blade a ridge and a crate rounded corners.
- **Light still counts.** Metal in a dark room is dark. Use `Unlit` for metal that is always bright.
- **Spot lights, fog and water treat metal like any other surface.** A [spot light](3d-lighting.md#spot-lights) brightens what the metal mirrors, in the light's colour; the lamp itself does not appear in it. With [[sdk::Reprojection3D]], a warped frame moves the reflection along with the surface, and the next rendered frame puts it right.
- About 12 sides around a smooth shape are enough. With fewer, the reflection can jump between triangles near the top and bottom.

### Your own picture

A `Picture` is a panorama: one image that shows everything around a place. Draw it twice as wide as high, for example 128x64 or 256x128, with the sky at the top, the horizon in the middle and the ground at the bottom. The middle of the image is what lies toward -Z, the right half is +X, and the left and right edges meet at +Z. Like every texture it is a PNG or JPEG with power-of-two sides. It is stored at 128x64, so a larger image does not look sharper. Strong light and dark areas near the horizon look more like metal than a detailed photo.

### Shiny parts of a model

A component setting covers the whole mesh. To make only the blade of a sword shiny, set it in the blade's material:

```json
{
  "version": 1,
  "color": [200, 205, 215],
  "reflection": "Chrome",
  "reflection_strength": 0.8,
  "reflection_tint": [220, 230, 255]
}
```

`reflection_picture` names the image when `reflection` is `"Picture"`. The entity's `reflection_strength` and tint are multiplied with the material's, so you can dim every shiny part of one object at once.

### Changing it while the game runs

All these fields change on the next frame. As with `texture`, switching never loads anything, so the scene must already have the look: another mesh, material or prefab in the scene uses it, or the game preloads it.

```cpp
#include "game_scene.hpp"
#include "scene_3d_game.hpp"
#include "three_d_components.hpp"

// Call after the level loads, outside update().
bool preload_gold(sdk::GameScene3D &game3d) {
  sdk::SceneError error;
  if(!game3d.scene().preload_reflection(sdk::ReflectionLook3D::Gold, "", error)) {
    blit::log("gold failed: %s", error.message);
    return false;
  }
  return true;
}

void turn_to_gold(sdk::GameScene &game) {
  sdk::MeshRenderer3D *sword = game.world.get<sdk::MeshRenderer3D>(game.world.find("sword"));
  if(sword != nullptr) {
    sword->reflection = sdk::ReflectionLook3D::Gold;
  }
}
```

### Shiny metal with Renderer3D

Without a scene, create a picture once with [[sdk::Renderer3D::create_reflection]] and name it in the render options. Any number of instances can share it.

```cpp
#include "three_d.hpp"

// Call while loading.
bool make_gold(sdk::Renderer3D &renderer, sdk::Instance3D coin, sdk::Error3D &error) {
  const sdk::Texture3D gold = renderer.create_reflection(sdk::ReflectionLook3D::Gold, error);
  if(!gold) {
    return false;
  }
  sdk::MeshRenderOptions3D options;
  options.double_sided = false;
  options.reflection.picture = gold;
  return renderer.set_render_options(coin, options, error);
}
```

`create_reflection` also takes a panorama or a [[sdk::Sky3DValue]], and [[sdk::Renderer3D::update_reflection]] repaints a picture when the sky changes, without allocating.

### What it costs

- **Memory:** 16 KiB and one texture for each look in use, however many meshes share it. The first look also needs a little working memory outside the resource budget: about 80 KiB at 320x240 with four bands and two render threads, less on smaller screens.
- **Time:** an untextured mesh at strength 1 is drawn like an ordinary textured mesh, plus a little work for each corner of each triangle. Below strength 1, and on large flat faces close to the camera, its pixels are visited twice. The cheapest shiny material is therefore untextured, at strength 1, with `double_sided` off. Meshes without a reflection cost the same as before. Measured on a Miyoo Mini Plus at 1 GHz, a gold sword held close takes about 0.3 ms more per frame than a textured one, and a gold ball that fills half the screen about 1 to 1.5 ms more.

## Scrolling a mesh texture

Attach `UvScroll3D` to the same entity as `Transform3D` and `MeshRenderer3D`. Set `scroll_u` and `scroll_v` (both 0 by default) in texture repeats per second; a negative speed reverses that axis. Both are live fields. Setting a speed to zero holds the current offset, and pausing the simulation stops the scroll. The texture must tile: its UVs wrap at the edges.

For water, use a repeating ripple texture and paint foam or depth tint into the mesh's vertex colours. Only the texture moves; the vertex tint, mesh shape, and collider stay in place. Each scrolling entity reserves its own renderer mesh for each drawn primitive so it can share the image with other entities without moving their textures.

## Vertex colours

A mesh can carry one colour per vertex, in the `colors` list of its `.mesh.json` (one `[r, g, b]` per vertex, 0 to 255) or in `Mesh3DView::colors` for meshes made in code.

### How they combine

The colour of a pixel is:

```text
texel (or white when untextured) x material colour x tint x vertex colour x lighting
```

Each factor is a 0 to 255 value treated as 0.0 to 1.0, so a white vertex colour changes nothing and a mesh whose colours are all white looks exactly like one without colours. Vertex colours work with textured and untextured materials; on a textured mesh they tint the texture. The tint is `MeshRenderer3D`'s `r`, `g`, `b` (white by default); see [Changing materials at runtime](#changing-materials-at-runtime).

![One vertex-coloured, textured house mesh three times: textured with vertex_colors off, tinted with r, g, b, and vertex colours only with textured off](../images/start/3d/material-looks.png)

How the colours spread across a triangle depends on the `lighting` mode:

| Lighting | Vertex colours |
| --- | --- |
| `Gouraud` | Each corner's colour is lit separately and the result is blended across the face. Gradients stay smooth. |
| `Flat` | The face uses the average of its three corner colours, lit once. A gradient becomes a pattern of solid faces. |
| `Unlit` | The face uses the average of its three corner colours, with no lighting. |

So vertex-colour gradients need `Gouraud`. A model painted with one colour per face keeps its colours in all three modes; only the shading changes.

Smooth or faceted shading also depends on the mesh's normals. Under `Gouraud`, faces that share vertices and normals shade smoothly across their edges, while faces with their own normals (as most low-poly exports have) show their facets. `Flat` always shows facets. The importer keeps the model's normals, uses OBJ smoothing groups, and generates face normals where a model has none.

### Import, sRGB and linear

The importer reads glTF `COLOR_0`, FBX colour sets and OBJ `v x y z r g b` lines.

| Source | Conversion |
| --- | --- |
| glTF / GLB | glTF stores colours in linear light. They are converted to sRGB bytes, the same way glTF base colours are, so they look as they did in the modelling tool. The alpha of a `VEC4` colour is ignored. |
| FBX | Colour values are stored as they are in the file, scaled from 0 to 1 to 0 to 255, with no colour-space conversion. |
| OBJ | The `r g b` values (0 to 1) are scaled to 0 to 255 as they are. |

If FBX colours look darker or lighter than in your modelling tool, check the tool's export colour-space setting, or export glTF instead. Vertices that a file leaves uncoloured (for example a glTF primitive without `COLOR_0` next to one with it) become white.

The renderer then multiplies these byte values directly. Lighting is not done in linear light, so a dark vertex colour under a bright light is not physically correct, but it matches what the editor's viewport shows.

### What the importer keeps

The importer stores colours in the cheapest form that keeps their look:

- All white: the colours are dropped.
- One colour per face: the faces are grouped into one submesh per colour, each with a tinted copy of its material. This costs nothing extra when drawing, but each colour is one more draw, and a mesh can have at most 64 submeshes.
- Real gradients, or more than 64 material and colour combinations: the colours are stored per vertex in `colors`, with a message for the second case.

Each colour channel is stored as an 8-bit sRGB value (0 to 255). glTF's linear values are converted to that; the other formats are scaled as they are.

### Painting vertex colours in Blender

Blender stores a Color Attribute either per vertex (the **Vertex** domain) or per corner of each face (the **Face Corner** domain).

- **Smooth colour.** Paint a **Vertex**-domain attribute. Painting one vertex fades its colour across every face around it. This imports as a per-vertex `colors` stream and needs `Gouraud` lighting to show the fade.
- **Hard-edged faces.** Use a **Face Corner** attribute, and in Vertex Paint mode turn on face selection masking, so a stroke only colours the corners of the selected faces. When every face ends up one colour, the importer turns the colours into tinted materials, one submesh per colour, which costs nothing per frame (up to 64 material and colour combinations).
- **Mixed.** A mesh with some gradients and some hard edges imports as a per-vertex stream. Hard edges survive in it, because the importer keeps one vertex per distinct corner colour.

Export settings:

| Format | Setting | Why |
| --- | --- | --- |
| glTF / GLB | **Data > Mesh > Vertex Color > Use Vertex Color**: **Active** | The default, **Material**, only exports `COLOR_0` when the Blender material uses the colour attribute as a base colour multiplier. **Active** exports the active colour attribute regardless. (Option names from the Blender 4.3 manual; check your version.) |
| FBX | **Vertex Colors**: **sRGB** (the default; `colors_type='SRGB'` in Blender's Python API) | The importer does not convert FBX colours, and the SDK stores sRGB values. **Linear** values would come out too dark. |
| OBJ | (none) | OBJ gives each position one colour, so corners of one vertex cannot differ. Hard-edged face painting is lost; use glTF or FBX for it. |

FBX colours are read per face corner. glTF stores one colour per vertex, so the exporter writes separate vertices wherever corner colours differ, and the importer receives the same corner colours. Only the first colour attribute is read; Blender's **Export all vertex colors** extras (`COLOR_1` and later) are ignored.

### Cost

- Memory: three bytes per triangle corner (per index) in the resource budget. Meshes without colours cost nothing extra. A mesh drawn with `vertex_colors` off keeps its colours in memory but draws at the uncoloured cost.
- Time: measured on the Miyoo Mini Plus at 1 GHz with the procedural benchmark (`docs/3DPerformance.md`, "Vertex colours"), coloured Flat meshes cost 0.9% to 3.1% more render time than uncoloured ones, and coloured Gouraud meshes 7% to 9% more. On a private test game's Town and Route scenes, gradient colours on every mesh cost about 2.5% (Town) and 5.6% (Route) of frame rate under Gouraud and were within run-to-run noise under Flat. These are short samples on one device.

For a face that is one solid colour, a separate material is cheaper than vertex colours.

### Limits

- The colour values cannot be changed after a mesh is created. A scene mesh's colours come from its `.mesh.json`. They can be switched off per entity with `MeshRenderer3D.vertex_colors`, which draws them as white.
- There is no per-vertex alpha.
- One colour set per mesh. A second set in the source model is ignored.

## Changing materials at runtime

What a game can change depends on whether it draws a saved scene (`MeshRenderer3D` through [[sdk::GameScene3D]]) or uses [[sdk::Renderer3D]] directly.

| Setting | Saved scene (`MeshRenderer3D`) | `Renderer3D` directly |
| --- | --- | --- |
| Lighting mode (`Gouraud`, `Flat`, `Unlit`) | `lighting`, next frame | [[sdk::Renderer3D::set_render_options]] |
| Texture filter (`Nearest`, `PixelArt`) | `filter`, next frame | `set_render_options` |
| Texture mapping (`Perspective`, `Affine`) | `texture_mapping`, next frame | `set_render_options` |
| Double-sided | `double_sided`, next frame | `set_render_options` |
| Visibility, shadow casting | `visible`, `cast_shadows`, next frame | Draw list, [[sdk::Renderer3D::set_cast_shadows]] |
| Tint colour | `r`, `g`, `b`, next frame | [[sdk::Renderer3D::set_material]] |
| Texture on or off | `textured`, next frame | `set_material` with an empty texture |
| Swap to another texture | `texture`, next frame, when the scene has loaded that texture | `set_material` |
| New pixels in the same texture (animation) | [[sdk::Scene3D::update_texture]] | [[sdk::Renderer3D::update_texture]] |
| Vertex colours on or off | `vertex_colors`, next frame | `MeshRenderOptions3D::vertex_colors` with `set_render_options` |
| [Shiny metal](#shiny-metal) | `reflection` and its strength and tint, next frame, when the scene has loaded that look | `MeshRenderOptions3D::reflection` with `set_render_options` |
| Ambient light level | `Light3D.ambient`, next frame; see [Ambient light](3d-lighting.md#ambient-light) | [[sdk::Renderer3D::set_ambient]] |
| Another mesh or material file | `mesh` and `material` paths: save and restore | Create the mesh or texture, then a new instance or `set_material` |
| Different vertex colour values | Mesh swap and restore | Create another mesh |

The scene copies these fields from the component on every update. The render options go to the renderer on every frame. The tint and texture fields reach the renderer only on the frame after they change (one `set_material` per primitive); while they stay the same they cost one comparison per update. None of the next-frame fields read files or allocate.

`mesh` and `material` are paths: the scene reads and prepares those files when it loads, and a frame after a path change fails with "asset path changed; reload or restore". Use the fields above when they cover the change; save and restore only for a different mesh or material file.

### Render options in a saved scene

```cpp
#include "game_scene.hpp"
#include "three_d_components.hpp"

// A quality setting for the whole scene: Flat lighting and affine textures are cheaper.
void set_low_quality(sdk::GameScene &game, bool low) {
  for(sdk::Entity entity = game.world.first_with<sdk::MeshRenderer3D>(); entity;
      entity = game.world.next_with<sdk::MeshRenderer3D>(entity)) {
    sdk::MeshRenderer3D *mesh = game.world.get<sdk::MeshRenderer3D>(entity);
    if(low) {
      mesh->lighting = sdk::LightingMode3D::Flat;
    } else {
      mesh->lighting = sdk::LightingMode3D::Gouraud;
    }
  }
}
```

### Tint, texture and vertex colours on one mesh

`r`, `g` and `b` tint the material colour: white (the default) keeps it, `255, 80, 80` makes it redder. `textured` turns the material's texture off and on. `vertex_colors` turns the mesh's vertex colours off (drawn as white) and on. A mesh imported with both vertex colours and a textured material can therefore show the texture, the colours, or both multiplied, switched on any frame.

```cpp
#include "game_scene.hpp"
#include "three_d_components.hpp"

enum class HouseLook { Textured, Painted, Both };

// "house" is one entity whose mesh has vertex colours and whose material has a texture.
bool set_house_look(sdk::GameScene &game, HouseLook look) {
  sdk::MeshRenderer3D *house = game.world.get<sdk::MeshRenderer3D>(game.world.find("house"));
  if(house == nullptr) {
    return false;
  }
  house->textured = look != HouseLook::Painted;
  house->vertex_colors = look != HouseLook::Textured;
  return true;
}

// Flash the hero red while it is hurt; white restores the material colour.
void show_hurt(sdk::MeshRenderer3D &hero, bool hurt) {
  hero.r = 255;
  if(hurt) {
    hero.g = 80;
    hero.b = 80;
  } else {
    hero.g = 255;
    hero.b = 255;
  }
}
```

### Switching to another texture

`texture` names a project-relative image to draw instead of the material's texture; empty uses the material's. Switching never reads a file while the game runs, so the scene must already have loaded the image. A texture is loaded when:

- any `MeshRenderer3D` in the scene names it in `texture`, including a hidden entity or a prefab that is never placed. It stays loaded for as long as the scene; or
- the game calls [[sdk::Scene3D::preload_texture]] after the scene loads. It stays loaded until the next load or restore.

Naming a texture the scene has not loaded makes the frame fail with "MeshRenderer3D texture is not loaded" (`InvalidTexture`), which `render_or_report` shows on screen, and nothing is loaded. Set the field back, or preload the texture first.

```cpp
#include "game_scene.hpp"
#include "scene_3d_game.hpp"
#include "three_d_components.hpp"

// Call after the level loads, outside update(): it reads and uploads the image once.
bool preload_night_window(sdk::GameScene3D &game3d) {
  sdk::SceneError error;
  if(!game3d.scene().preload_texture("assets/textures/window_night.png", error)) {
    blit::log("night texture failed: %s", error.message);
    return false;
  }
  return true;
}

bool set_night(sdk::GameScene &game, bool night) {
  sdk::MeshRenderer3D *window = game.world.get<sdk::MeshRenderer3D>(game.world.find("window"));
  if(window == nullptr) {
    return false;
  }
  if(night) {
    return sdk::set_text(window->texture, "assets/textures/window_night.png");
  }
  window->texture[0] = '\0';
  return true;
}
```

Each loaded texture counts against the renderer's texture count and resource budget, like any other texture.

### Animating a texture's pixels

[[sdk::Scene3D::update_texture]] replaces the pixels of a loaded texture with new ones of the same size: no file access and no allocation, so it can run every frame for water, screens or scrolling signs. It takes the image path the texture was loaded by (a `texture` field or `preload_texture`). Every mesh showing that image draws the new pixels from the next frame, including meshes whose material uses it. The pixels are SDK RGB565 (red in the low five bits). The next load or restore shows the image file again.

```cpp
#include "scene_3d_game.hpp"

// The same size as assets/textures/water.png, which the scene loads with preload_texture.
constexpr int water_size = 16;
uint16_t water_pixels[water_size * water_size];

uint16_t rgb565(unsigned r, unsigned g, unsigned b) {
  return uint16_t((r >> 3) | ((g >> 2) << 5) | ((b >> 3) << 11));
}

// Diagonal stripes that move one texel every 100 ms.
bool animate_water(sdk::GameScene3D &game3d, uint32_t time) {
  unsigned shift = time / 100;
  for(int y = 0; y < water_size; ++y) {
    for(int x = 0; x < water_size; ++x) {
      unsigned wave = (unsigned(x + y) + shift) % 8;
      water_pixels[y * water_size + x] = rgb565(20, 80 + wave * 10, 160 + wave * 10);
    }
  }
  sdk::Error3D error;
  return game3d.scene().update_texture("assets/textures/water.png", {water_pixels, water_size, water_size}, error);
}
```

An update copies two bytes per pixel, so a 16x16 texture is 512 bytes a frame. It fails with `InvalidTexture` for another size and `InvalidHandle` for an image the scene has not loaded.

The every-frame claim is now measured, and the limit is bytes per frame rather than the call. Re-uploading before every frame on a Miyoo Mini Plus at 1 GHz is inside the noise of a 10.6 ms frame up to 32 KiB a frame: 8x8, 16x16, 32x32, 64x64 and 128x128 all land between -0.1% and +0.2% renderer process CPU, against a measured pass-to-pass floor of about 0.5%. A 256x256 screen repainted every frame is the one case that costs anything: **+2.4%** process CPU and **+4.9%** wall, 270 us a frame, about 2.1 us per KiB or 4.1 ns per texel. Animating several textures adds their bytes up. These numbers are without mipmaps. Nothing about an update changes the image, so it is safe on screens that must not shimmer.

### Switching between two meshes instantly

To switch between two different meshes (or two material files) with no load, author both as two entities at the same place, and show one. Both are prepared when the scene loads, so switching is just the `visible` field. The cost is the second mesh's memory; a hidden mesh is not drawn. For a texture, tint or vertex-colour change on one mesh, use the fields above instead.

```cpp
#include "game_scene.hpp"
#include "three_d_components.hpp"

// "door_closed" and "door_open" are two entities in the scene with the same Transform3D.
bool show_open_door(sdk::GameScene &game, bool open) {
  sdk::MeshRenderer3D *closed = game.world.get<sdk::MeshRenderer3D>(game.world.find("door_closed"));
  sdk::MeshRenderer3D *opened = game.world.get<sdk::MeshRenderer3D>(game.world.find("door_open"));
  if(closed == nullptr || opened == nullptr) {
    return false;
  }
  closed->visible = !open;
  opened->visible = open;
  return true;
}
```

### Swapping the mesh or material file

To use a mesh or material file the scene did not load, write the new path and then save and restore the world. Restoring prepares the new files, replaces every entity with a copy that keeps your changes, and keeps the old scene if anything fails. It reads files and allocates, causing a visible hitch, and it resets sprite animation and physics, so do it at a pause, a menu or a scene change, not every frame.

```cpp
#include "game_scene.hpp"
#include "scene.hpp"
#include "three_d_components.hpp"

// Big enough for this game's largest scene; save() reports a negative size when it is not.
char snapshot_buffer[64 * 1024];

bool swap_material(sdk::GameScene &game, const char *entity_name, const char *material_path) {
  sdk::MeshRenderer3D *mesh = game.world.get<sdk::MeshRenderer3D>(game.world.find(entity_name));
  sdk::SceneRuntime *runtime = game.scene_runtime();
  if(mesh == nullptr || runtime == nullptr) {
    return false;
  }
  if(!sdk::set_text(mesh->material, material_path)) {
    return false;
  }
  int length = runtime->save(snapshot_buffer, int(sizeof(snapshot_buffer)));
  if(length < 0) {
    return false;
  }
  sdk::SceneError error;
  if(!runtime->restore(std::string_view(snapshot_buffer, size_t(length)), error)) {
    blit::log("material swap failed: %s", error.message);
    return false;
  }
  return true;
}
```

After the restore, every entity handle and component pointer from before is stale. Find entities again by name. If the restore fails, the edited path is still in the old world, so the next frame reports it; set the old path back.

### Changing materials with Renderer3D

A game that draws with [[sdk::Renderer3D]] itself can change the texture and tint of an instance at any time with [[sdk::Renderer3D::set_material]], and the render options, including whether vertex colours are used, with [[sdk::Renderer3D::set_render_options]]. Neither allocates.

```cpp
#include "three_d.hpp"

// Show the instance textured and white, or untextured in a flat tint.
bool set_textured(sdk::Renderer3D &renderer, sdk::Instance3D instance, sdk::Texture3D texture,
                  bool textured, sdk::Error3D &error) {
  if(textured) {
    return renderer.set_material(instance, texture, {255, 255, 255}, error);
  }
  return renderer.set_material(instance, sdk::Texture3D{}, {90, 160, 220}, error);
}

// Pixel-art filtering, Flat lighting, and the mesh's vertex colours drawn as white.
bool use_pixel_art(sdk::Renderer3D &renderer, sdk::Instance3D instance, sdk::Error3D &error) {
  sdk::MeshRenderOptions3D options;
  options.lighting = sdk::LightingMode3D::Flat;
  options.filter = sdk::TextureFilter3D::PixelArt;
  options.texture_mapping = sdk::TextureMapping3D::Perspective;
  options.double_sided = false;
  options.vertex_colors = false;
  return renderer.set_render_options(instance, options, error);
}
```

[[sdk::Renderer3D::update_texture]] replaces a texture's pixels with new ones of the same size, without allocating, for animated textures such as water or screens. Vertex colour values belong to the mesh and are copied when it is created; instances that share a mesh can each turn them off with `MeshRenderOptions3D::vertex_colors`.
