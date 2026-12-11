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
- Opaque PNG and JPEG diffuse textures, copied into the project.
- Vertex colours (see [Vertex colours](#vertex-colours)).

What is skipped, each with a message: skins (the mesh imports as static geometry), morph targets (the base shape is used), animations (the rest pose is used), point and line primitives, and zero-area triangles. Transparency, texture transforms and non-diffuse material settings are ignored, and textures that are not PNG or JPEG import untextured. A mesh can have at most 64 submeshes; merge materials in the source model if it has more.

## Import a model

1. Copy the model (with its textures and other files) into the project, for example into `sources/models/`.
2. Choose **File > Import > Model...**, or click **Import Model...** in the **Meshes** panel.
3. Choose the model: pick it from **Project model**, type its path in **Model source**, or click **Browse...**. The dialog shows the detected **Format**.
4. Check **Name and path**: **Name** is the model's file name and **Path** is `assets/mesh`. The `.mesh.json` extension is added for you.
5. Click **Import**.

![The Import Model dialog with a GLB model chosen](../images/editor/meshes/import-model-dialog.png)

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

## The Meshes panel

Opening a `.mesh.json` from **Project Files** opens it in **Meshes**, one tab per mesh. The preview renders the mesh with the SDK's 3D renderer and one directional light.

![The Meshes panel previewing an imported model with vertex colours](../images/editor/meshes/meshes-panel.png)

| Control | Action |
| --- | --- |
| **Import Model...** | Opens the import dialog. |
| **Reload 3D Assets** | Reads meshes, materials and textures from disk again. |
| **Edit Mesh JSON** | Opens the mesh file as text in **Documents**. |
| **Reimport Model** | Rebuilds the mesh from its source; see below. |
| **Frame Mesh** | Frames the whole mesh. |
| **Dependencies** | Lists the files the mesh uses: materials and textures. |

Navigate the preview as in a 3D scene: right drag or <kbd>Alt</kbd>+left drag to orbit, middle drag or <kbd>Shift</kbd>+left drag to pan, and the wheel to dolly. The orientation gizmo works as well.

To use the mesh, drag it from **Project Files** onto a 3D scene, or use **Scene tools... > Place mesh** in the 3D viewport. See [Place objects](three-d.md#place-objects).

## Reimport after editing

Edit the model in your modelling tool and save it over the original file, then click **Reimport Model**. The editor rebuilds the mesh, materials and textures in place, and scenes that use the mesh show the change.

Reimport reads, in order of preference:

1. The snapshot copy in `sources/obj/i<id>/`, if you edited it.
2. The original model file, if it still exists.
3. The unedited snapshot.

Reimport refuses to overwrite generated files that were changed by hand since the import, and reports which file changed. Import again to a new name instead. Reimport also needs the same user on the same computer as the first import; a copied project from another computer must be imported to a new name.

**Reimport Model** is disabled while material or mesh documents have unsaved changes.

## Vertex colours

Vertex colours are read from glTF `COLOR_0`, FBX colour sets and OBJ `v x y z r g b` lines. The importer stores them in the cheapest form that keeps their look:

- If every vertex is white, the colours are dropped.
- If each face has one colour (all three corners the same), faces are grouped into one submesh per colour, each with a tinted copy of its material. This costs nothing extra when drawing.
- If faces blend between colours (a real gradient), the colours are stored per vertex in the mesh's `colors` list. If flat colours would need more than 64 material and colour combinations, they are stored per vertex too, with a message.

A vertex colour multiplies the material colour and texture. How a gradient looks also depends on the `lighting` mode of the `MeshRenderer3D` that draws it: **Gouraud** blends the colours across each face, while **Flat** and **Unlit** give each face the average of its corners. See [Lighting](three-d.md#lighting).

For a worked example of lighting and vertex colours, see the tutorial [Import a model and set its lighting](tutorials/import-model.md).
