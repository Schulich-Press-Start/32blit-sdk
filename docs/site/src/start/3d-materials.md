---
title: Materials, textures and vertex colours
nav_title: Materials and textures
order: 110
group: 3D games
summary: Material files, texture formats and limits, cutout, texture filters, perspective and affine mapping, vertex colours, and which material settings a game can change while it runs.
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

Each primitive (submesh) of a `.mesh.json` names its own material. `MeshRenderer3D.material`, when set, replaces the material of every primitive of that mesh. Model import writes one material per source material; see [Meshes and model import](../editor/meshes-import.md). The editor edits materials in **Documents**; see [Materials](../editor/three-d.md#materials).

## Textures

| Rule | Detail |
| --- | --- |
| File formats | PNG and JPEG. Other formats fail to load; on import they become untextured with a message. |
| Size | Width and height must each be a power of two (1, 2, 4 ... 2048), at most 2048x2048. Non-square sizes such as 256x64 are fine. |
| Transparency | Mesh textures must be fully opaque. A pixel with alpha below 255 fails the load with "3D textures must be fully opaque". |
| Colour depth | Converted to RGB565 when loaded, so 24-bit colours are rounded to 5, 6 and 5 bits. Smooth gradients can show bands. |
| Wrapping | Texture coordinates outside 0 to 1 repeat the texture. There is no clamp mode for meshes. |
| Memory | Two bytes per texel in the renderer's resource budget: a 256x256 texture is 128 KiB. |

The SDK does not build mipmaps. A large texture on a small or distant face is sampled sparsely and shimmers as the camera moves. Size textures for how big they appear on screen, not larger.

If you pack several images into one atlas texture, leave padding around each image, or inset the UVs by half a texel. Filtering near a UV edge reads the neighbouring texels, and the texture repeats across its own edges.

### Alpha and cutout

Meshes are always opaque. For leaves, fences, grass and other shapes with holes, use a `Sprite3D` billboard with **Cutout** blending, which discards texels below `alpha_cutoff`, or model the shape as geometry. See [Sprites, billboards and world UI](3d-billboards.md#cutout-and-alpha-blending).

## Texture filters

`MeshRenderer3D.filter` (and `Sprite3D.filter`) picks how texels become screen pixels.

| Filter | Look | Use for |
| --- | --- | --- |
| `Nearest` (default) | Each screen pixel takes the nearest texel. When a texture is magnified by a non-whole factor, some texel rows and columns are repeated and others are not, and which ones changes as the camera moves. | Photographic and noisy textures, distant surfaces, the lowest cost. |
| `PixelArt` | Each texel stays a solid block, and only the screen pixels that straddle a texel edge are blended. Texels keep even proportions as the object moves. | Pixel-art textures seen close up, where `Nearest` makes texels wobble in size. |

`PixelArt` reads up to four texels for a pixel on a texel edge, where `Nearest` reads one. The documented measurements do not include a `PixelArt` timing. It is not a minification filter: a texture shrunk far below its size still shimmers.

## Texture mapping: perspective or affine

`MeshRenderer3D.texture_mapping` chooses how texture coordinates follow depth.

- `Perspective` (default) computes the texture coordinate at each pixel centre, so textures stay straight on surfaces seen at an angle.
- `Affine` steps texture coordinates linearly across the screen. It skips the per-pixel perspective work, but a texture on a large face that recedes from the camera bends visibly, and the bending moves as the camera moves.

Use `Perspective` for floors, walls, roads and any large face the camera gets near or sees at a low angle. `Affine` is fine for small or distant objects, faces that stay roughly parallel to the screen, and a deliberate retro look. The documented measurements do not include an affine timing, so measure the gain in your own scene before trading the look for it.

Splitting a large face into several smaller triangles reduces affine bending, at the cost of more vertices.

## Vertex colours

A mesh can carry one colour per vertex, in the `colors` list of its `.mesh.json` (one `[r, g, b]` per vertex, 0 to 255) or in `Mesh3DView::colors` for meshes made in code.

### How they combine

The colour of a pixel is:

```text
texel (or white when untextured) x material colour x vertex colour x lighting
```

Each factor is a 0 to 255 value treated as 0.0 to 1.0, so a white vertex colour changes nothing and a mesh whose colours are all white looks exactly like one without colours. Vertex colours work with textured and untextured materials; on a textured mesh they tint the texture.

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

- Memory: three bytes per triangle corner (per index) in the resource budget. Meshes without colours cost nothing extra.
- Time: measured on the Miyoo Mini Plus at 1 GHz with the procedural benchmark (`docs/3DPerformance.md`, "Vertex colours"), coloured Flat meshes cost 0.9% to 3.1% more render time than uncoloured ones, and coloured Gouraud meshes 7% to 9% more. On a private test game's Town and Route scenes, gradient colours on every mesh cost about 2.5% (Town) and 5.6% (Route) of frame rate under Gouraud and were within run-to-run noise under Flat. These are short samples on one device.

For a face that is one solid colour, a separate material is cheaper than vertex colours.

### Limits

- Vertex colours cannot be changed or switched off after a mesh is created. A scene mesh's colours come from its `.mesh.json`.
- There is no per-vertex alpha.
- One colour set per mesh. A second set in the source model is ignored.

## Changing materials at runtime

What a game can change depends on whether it draws a saved scene (`MeshRenderer3D` through [[sdk::GameScene3D]]) or uses [[sdk::Renderer3D]] directly.

| Setting | Saved scene (`MeshRenderer3D`) | `Renderer3D` directly |
| --- | --- | --- |
| Lighting mode (`Gouraud`, `Flat`, `Unlit`) | Field, next frame | [[sdk::Renderer3D::set_render_options]] |
| Texture filter (`Nearest`, `PixelArt`) | Field, next frame | `set_render_options` |
| Texture mapping (`Perspective`, `Affine`) | Field, next frame | `set_render_options` |
| Double-sided | Field, next frame | `set_render_options` |
| Visibility, shadow casting | Fields, next frame | Draw list, [[sdk::Renderer3D::set_cast_shadows]] |
| Texture on or off | Material swap and restore, or two entities | [[sdk::Renderer3D::set_material]] with an empty texture |
| Swap to another texture | Material swap and restore, or two entities | `set_material` |
| Tint colour | Material swap and restore, or two entities | `set_material` |
| New pixels in the same texture (animation) | Not possible | [[sdk::Renderer3D::update_texture]] |
| Vertex colours versus texture on one mesh | Two entities, or mesh and material swap and restore | Two meshes, one with colours |
| Change or remove vertex colours | Mesh swap and restore | Not possible on an existing mesh; create another mesh |

The fields in the first rows are copied from the component on every update and sent to the renderer on every frame, so writing them is cheap and needs no reload. `mesh` and `material` are paths: the scene reads and prepares those files when it loads, and a frame after a path change fails with "asset path changed; reload or restore".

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

### Switching between two looks instantly

To switch a mesh between two materials (textured and untextured, two textures, two tints, or vertex colours and a texture) with no load, author both versions as two entities at the same place, and show one. Both are prepared when the scene loads, so switching is just the `visible` field. The cost is the second version's memory; a hidden mesh is not drawn.

For vertex colours versus a texture, the two entities use two meshes: one `.mesh.json` with `colors` and an untextured white material, one without `colors` and with the textured material. Import the model twice, or copy the mesh file and remove its `colors` list.

```cpp
#include "game_scene.hpp"
#include "three_d_components.hpp"

// "house_textured" and "house_painted" are two entities in the scene with the same Transform3D.
bool show_painted_house(sdk::GameScene &game, bool painted) {
  sdk::MeshRenderer3D *textured = game.world.get<sdk::MeshRenderer3D>(game.world.find("house_textured"));
  sdk::MeshRenderer3D *colored = game.world.get<sdk::MeshRenderer3D>(game.world.find("house_painted"));
  if(textured == nullptr || colored == nullptr) {
    return false;
  }
  textured->visible = !painted;
  colored->visible = painted;
  return true;
}
```

### Swapping the material file

To use a material the scene did not load, write the new path and then save and restore the world. Restoring prepares the new material (and any new mesh), replaces every entity with a copy that keeps your changes, and keeps the old scene if anything fails. It reads files and allocates, and it resets sprite animation and physics, so do it at a pause, a menu or a scene change, not every frame.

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

A game that draws with [[sdk::Renderer3D]] itself can change the texture and tint of an instance at any time with [[sdk::Renderer3D::set_material]], and the render options with [[sdk::Renderer3D::set_render_options]]. Neither allocates.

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

bool use_pixel_art(sdk::Renderer3D &renderer, sdk::Instance3D instance, sdk::Error3D &error) {
  sdk::MeshRenderOptions3D options;
  options.lighting = sdk::LightingMode3D::Flat;
  options.filter = sdk::TextureFilter3D::PixelArt;
  options.texture_mapping = sdk::TextureMapping3D::Perspective;
  options.double_sided = false;
  return renderer.set_render_options(instance, options, error);
}
```

[[sdk::Renderer3D::update_texture]] replaces a texture's pixels with new ones of the same size, without allocating, for animated textures such as water or screens.

Vertex colours belong to the mesh and are copied when it is created. To switch one object between vertex colours and a texture, create two meshes from the same vertices (one with `colors`, one without) and an instance of each, then draw only the one you want with [[sdk::Renderer3D::render_instances]]:

```cpp
#include "three_d.hpp"

sdk::Instance3D painted_house;
sdk::Instance3D textured_house;

bool draw_house(sdk::Renderer3D &renderer, bool painted, sdk::Error3D &error) {
  sdk::Instance3D shown[1];
  if(painted) {
    shown[0] = painted_house;
  } else {
    shown[0] = textured_house;
  }
  return renderer.render_instances(blit::screen, shown, 1, error);
}
```

Both meshes count against the resource budget, and the coloured one adds three bytes per index.
