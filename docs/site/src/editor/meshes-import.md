---
title: Meshes and model import
nav_title: Meshes and import
order: 140
group: Panels
summary: Import static glTF, GLB, FBX and OBJ models as native meshes and materials, preview them in the Meshes panel, keep vertex colours, and reimport after editing the source.
---

3D scenes draw native mesh files (`.mesh.json`) with material files (`.material.json`) and textures. You make them by importing a model from a modelling tool. Model import and the **Meshes** panel are part of the Windows desktop editor.

## Supported formats

| Format | Files |
| --- | --- |
| glTF 2.0 | `.gltf` (JSON, with its `.bin` and images beside it or as data URIs) and `.glb` (binary, images in the buffer) |
| FBX | `.fbx`, with embedded images or image files beside it |
| Wavefront OBJ | `.obj` with its `.mtl` and images beside it |

The importer chooses the reader from the file extension. Every file the model uses must be in the model's folder or below it.

What is imported:

- Triangles. Polygons, strips and fans are triangulated. Node transforms are baked into the vertices.
- Normals. Flat normals are generated where the model has none.
- The first UV set.
- Diffuse (base) colours, which become materials.
- PNG and JPEG diffuse textures, copied into the project. PNG alpha is rendered as cutout coverage.
- Vertex colours (see [Vertex colours](#vertex-colours)).
- glTF / GLB skeletons and animations: a single-skin glTF/GLB writes a `skin` stream into `.mesh.json` (two heaviest influences per vertex, normalized to 255), a sibling `s0.skel.json` (up to 32 parent-first bones) and, when the file has animation channels on those bones, `a0.anim3d.json` (up to 16 clips, 32 tracks per clip, 256 keyframes per track). Attach them to an entity with `Animator3D`.

What is skipped, each with a message: FBX skins and animations (imported as static geometry in rest pose), glTF skins with more than 32 joints or non-TRS (sheared/mirrored) joint chains (imported as static geometry), morph targets (the base shape is used), point and line primitives, and zero-area triangles. Mesh materials use a fixed alpha cutoff of 0.5; material-level translucency and custom cutoff values are not applied. Texture transforms and non-diffuse material settings (normal, emissive, metallic, roughness and specular maps) are ignored, and textures that are not PNG or JPEG import untextured. Only the first UV set and the first colour set are read, and the alpha of vertex colours is dropped. A mesh can have at most 64 submeshes; merge materials in the source model if it has more.

Limits of the result: 3 to 65535 vertices and at most 196605 indices (65535 triangles) per mesh. Split larger models into several meshes in the modelling tool. A rig adds its own limits: 32 bones, 16 clips, 32 tracks per clip and 256 keyframes per track; the importer refuses or trims instead of writing rig files the game would reject.

## Skinned models

A glTF/GLB file with one skin imports the rig beside the mesh: each vertex keeps its two heaviest bone influences (weights renormalised to 255), bones are renumbered parent-first, and joint animation is baked into per-bone tracks, so [[sdk::Animator3D]] can play the file's clips with no extra work. The importer writes three files: the `.mesh.json` gains a `skin` stream, and `s0.skel.json` plus `a0.anim3d.json` sit beside it. **Reimport Model** refreshes all three.

- A skinned mesh node's own transform is ignored, matching glTF; the joints place the geometry.
- Geometry inside a skinned model that is not weighted (a prop glued to a bone, or a primitive without `JOINTS_0`) is pinned to the rig's `static` bone and stays put while the rig moves.
- glTF's four influences per vertex become two: the two heaviest are kept and renormalised, the other two are dropped.
- Scale and axes apply to bones, bind matrices and animation the same way they apply to vertices, so a rigged model imports correctly whatever axes you choose.
- A model with two or more different skins is refused: export one skinned mesh per file.
- STEP keyframes ease instead of popping, CUBICSPLINE keys keep only their values, and channels that animate morphs or non-skeleton nodes are skipped, each with a message.
- A clip named longer than 63 bytes is shortened at import, because that is the space an `Animator3D` has for a clip name.

## Scale and axes

Scenes use metres, with Y up and a right-handed coordinate system.

| Format | How it is converted |
| --- | --- |
| glTF / GLB | glTF already uses metres, Y up and right-handed axes, so positions are kept. Node transforms are applied, except on a skinned mesh: its own node transform is ignored (as glTF requires) and the joints pose it instead. |
| FBX | Converted from the file's own axes and units to Y up and metres, so a Z-up model in centimetres arrives upright and the right size. Node transforms are applied. |
| OBJ | Imported as written. OBJ has no unit or axis information, so export with Y up and one unit per metre, or set the scale and axes below. Otherwise a model from a Z-up tool arrives lying on its back. |

The import dialog's **Scale**, **Source up axis** and **Source forward axis** then place the model, after the conversion above and with every format. For a rigged glTF they apply to bones, bind matrices and animation too, so the skin keeps fitting the mesh:

| Option | Default | Effect |
| --- | --- | --- |
| **Scale** | 1 | Multiplies every position. 0.01 turns a model made in centimetres into metres. |
| **Source up axis** | +Y | The source axis that points up. It becomes +Y. |
| **Source forward axis** | +Z | The source axis the model's front faces. It becomes +Z, the side a glTF model faces. It must differ from the up axis. |

The axes rotate positions and normals together, without mirroring, so faces keep their winding. For an OBJ exported from Blender without axis conversion, choose up **+Z** and forward **-Y**. The defaults change nothing: the files are byte for byte what an import without the options writes. A scale or axis choice other than the default is stored in the import record, and **Reimport Model** repeats it.

Mirrored node transforms (negative scale) are handled: their faces are turned back so they still face outwards. You can still set the `Transform3D` scale and rotation of the entity that draws the mesh as well.

Texture coordinates are converted to the SDK's top-left origin. OBJ and FBX store V from the bottom, so V is flipped; glTF already matches.

### Materials

Each source material becomes a `.material.json` with its diffuse colour and diffuse texture:

| Format | Colour | Texture |
| --- | --- | --- |
| glTF / GLB | `baseColorFactor`, converted from linear to sRGB | `baseColorTexture` |
| FBX | Diffuse colour, as stored | Diffuse texture, embedded or beside the file |
| OBJ / MTL | `Kd`, as stored | `map_Kd` (a plain relative path; `map_Kd` options are rejected) |

Material textures must be PNG or JPEG files with power-of-two sizes up to 2048 pixels. PNG alpha becomes cutout coverage; see [Materials, textures and vertex colours](../start/3d-materials.md#textures).

## Import a model

1. Copy the model (with its textures and other files) into the project, for example into `sources/models/`.
2. Choose **File > Import > Model...**, or click **Import Model...** in the **Meshes** panel.
3. Choose the model: pick it from **Project model**, type its path in **Model source**, or click **Browse...**. The dialog shows the detected **Format**.
4. Check **Name and path**: **Name** is the model's file name and **Path** is `assets/mesh`. The `.mesh.json` extension is added for you.
5. If the model is not in metres with Y up, set **Scale**, **Source up axis** and **Source forward axis**; see [Scale and axes](#scale-and-axes).
6. Click **Import**.

![The Import Model dialog with an OBJ model, Scale 0.01, Source up axis +Z and Source forward axis -Y](../images/editor/meshes/import-model-dialog.png)
<!-- shot: editor/meshes/import-model-dialog.png | retake with the current text about skins: an OBJ model, Scale 0.01, Source up axis +Z, Source forward axis -Y; a copy of examples/three-d-workshop, File > Import model dialog open -->

The new mesh opens in **Meshes**. If the import produced messages (for example, a skipped animation), they appear in **Project Files**. If the import fails, the dialog shows the reason with the file and line, and no files are written.

> Note: Save any open material or mesh text documents before importing. The **Import** button stays disabled until they are saved.

### Files an import creates

| File | Contents |
| --- | --- |
| `assets/mesh/<name>.mesh.json` | The mesh: vertices, submeshes and, if needed, vertex colours. This is the file scenes use. |
| `assets/mesh/<name>.mesh.json.import.json` | The import record: the source model, a copy of it, and the files this import owns. |
| `assets/obj/i<id>/m0.material.json`, `m1...` | One material per source material and colour. |
| `assets/obj/i<id>/t0.png`, `t1...` | Copied textures. |
| `sources/obj/i<id>/` | A snapshot copy of the source model and its files. |

A first import never replaces existing files. To import the same model again as a new mesh, choose a different name.

### The import record

`<name>.mesh.json.import.json` lets **Reimport Model** find the source again and prove which files the import owns. It is meant to be committed with the project, so it never holds a path on your computer:

| Field | Meaning |
| --- | --- |
| `mesh` | The mesh this record belongs to. |
| `original_source`, `original_source_project` | The model's path relative to the project folder, when the model was inside the project (for example `sources/floor.obj`). |
| `original_source_external` | `true` when the model was outside the project. Then only its file name is recorded, and reimport rebuilds from the project's snapshot copy. |
| `source_snapshot`, `sources` | The snapshot copy in `sources/obj/i<id>/`, and each source file with its project-relative path and SHA-256 hash. |
| `owned` | Every file the import wrote, with its SHA-256 hash, so reimport can tell whether you edited one by hand. |
| `transform` | Only when the import used a scale or axes other than the default: `scale` (a number), `up` and `forward` (`"+x"`, `"-x"`, `"+y"`, `"-y"`, `"+z"` or `"-z"`). Reimport repeats it. |
| `authentication` | A signature made with a key kept in your user profile, outside the project. |

Keep the model inside the project (for example in `sources/models/`) if you want reimport to pick up edits to it directly. Records written by older SDK versions with an absolute path still reimport, and are rewritten in the portable form.

Do not edit the record by hand: an edited record no longer matches its signature, and reimport refuses it.

## The Meshes panel

Opening a `.mesh.json` from **Project Files** opens it in **Meshes**, one tab per mesh. The preview renders the mesh with the SDK's 3D renderer and one directional light.

![The Meshes panel previewing an imported model with vertex colours](../images/editor/meshes/meshes-panel.png)
<!-- shot: editor/meshes/meshes-panel.png | retake with the current legend: an imported model with vertex colours; a copy of examples/three-d-workshop, Meshes panel open -->

| Control | Action |
| --- | --- |
| **Import Model...** | Opens the import dialog. |
| **Reload 3D Assets** | Reads meshes, materials and textures from disk again. |
| **Edit Mesh JSON** | Opens the mesh file as text in **Documents**. |
| **Reimport Model** | Rebuilds the mesh from its source; see below. |
| **Frame Mesh** | Frames the whole mesh. |
| **Dependencies** | Lists the files the mesh uses: materials and textures. |

Navigate the preview as in a 3D scene: right drag or <kbd>Alt</kbd>+left drag to orbit, middle drag or <kbd>Shift</kbd>+left drag to pan, and the wheel to dolly. The orientation gizmo works as well.

To use the mesh, drag it from **Project Files** onto a 3D scene, or use **Scene tools... > Add mesh...** in the 3D viewport. See [Place objects](three-d.md#place-objects).

## Reimport after editing

Edit the model in your modelling tool and save it over the original file, then click **Reimport Model**. The editor rebuilds the mesh, materials and textures in place, and scenes that use the mesh show the change.

Reimport reads, in order of preference:

1. The snapshot copy in `sources/obj/i<id>/`, if you edited it.
2. The original model file, if it was inside the project and still exists.
3. The unedited snapshot. A model that was outside the project is always rebuilt from its snapshot, with a message saying so; copy the changed model over the snapshot, or move the model into the project and import it again, to pick up edits.

Reimport refuses to overwrite generated files that were changed by hand since the import, and reports which file changed. Import again to a new name instead. Reimport also needs the same user on the same computer as the first import, because the signing key stays on that computer; a project copied to another computer must be imported to a new name.

**Reimport Model** is disabled while material or mesh documents have unsaved changes.

## Vertex colours

Vertex colours are read from glTF `COLOR_0`, FBX colour sets and OBJ `v x y z r g b` lines. The importer stores them in the cheapest form that keeps their look:

- If every vertex is white, the colours are dropped.
- If each face has one colour (all three corners the same), faces are grouped into one submesh per colour, each with a tinted copy of its material. This costs nothing extra when drawing.
- If faces blend between colours (a real gradient), the colours are stored per vertex in the mesh's `colors` list. If flat colours would need more than 64 material and colour combinations, they are stored per vertex too, with a message.

A vertex colour multiplies the material colour and texture. How a gradient looks also depends on the `lighting` mode of the `MeshRenderer3D` that draws it: **Gouraud** blends the colours across each face, while **Flat** and **Unlit** give each face the average of its corners. See [Lighting](three-d.md#lighting).

For a worked example of lighting and vertex colours, see the tutorial [Import a model and set its lighting](tutorials/import-model.md).

glTF colours are linear and are converted to sRGB; FBX and OBJ colours are stored as they are. See [Vertex colours](../start/3d-materials.md#vertex-colours) for how they combine with textures and lighting, and what they cost.

## Importing from code

Tools and build scripts can import without the editor. [[sdk::import_model]] and [[sdk::reimport_model]] in `model_import.hpp` (CMake target `BlitModelImport`) do exactly what the dialog and **Reimport Model** do. They run on the desktop only: games load the resulting `.mesh.json` files, never source models.

```cpp
#include "model_import.hpp"

// The crate was modelled in Blender in centimetres, Z up, facing -Y.
bool import_crate(const std::filesystem::path &project) {
  sdk::ModelImportOptions options;
  options.transform = sdk::ModelImportTransform{0.01, sdk::ModelImportAxis::PositiveZ, sdk::ModelImportAxis::NegativeY};
  sdk::ModelImportResult result = sdk::import_model(project / "sources/models/crate.obj", project,
                                                    "assets/mesh/crate.mesh.json", options);
  for(const sdk::ModelImportDiagnostic &message : result.diagnostics) {
    blit::log("%s:%d: %s", message.file.generic_u8string().c_str(), int(message.line), message.message.c_str());
  }
  return result.success;
}
```

The mesh path is project-relative and at most 63 bytes. `result.diagnostics` holds the errors on failure and the skipped-feature messages on success. On failure nothing is written. `ModelImportOptions::transform` left empty imports with the default scale and axes, and makes [[sdk::reimport_model]] repeat the recorded ones; [[sdk::recorded_model_import_transform]] reads them back.
