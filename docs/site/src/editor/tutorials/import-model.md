---
title: Import a model and set its lighting
nav_title: Import a model
order: 50
summary: Import a GLB or FBX model with vertex colours, place it in a new 3D scene, compare the Gouraud, Flat and Unlit lighting modes, and give it a different material.
---

In this tutorial you import a model with vertex colours, place it in a 3D scene, try the three lighting modes and change its material. Every change shows in the viewport at once. You do not write any code.

You will need:

- The Windows desktop editor. Model import and 3D scenes are not available in the browser editor.
- A copy of `examples/three-d-workshop` from the SDK. Work on a copy so the original example stays unchanged.
- A model with vertex colours, saved as `.glb`, `.gltf` or `.fbx`. This tutorial uses `gradient_cube.glb`, a cube whose corners have different colours. In Blender, paint a **Color Attribute** and export as glTF binary.

## 1. Import the model

1. Copy the model into your project copy, into a new folder `sources/models/`.
2. Choose **File > Open Project...** and select your project copy.
3. Choose **File > Import > Model...**.
4. Open the **Project model** dropdown and choose `sources/models/gradient_cube.glb`. The dialog shows **Format: glTF 2.0 binary (GLB)**.
5. Leave **Name** as `gradient_cube` and **Path** as `assets/mesh`. Click **Import**.

![The Import Model dialog with gradient_cube.glb chosen](../../images/editor/tut-model/import-dialog.png)

The new mesh opens in the **Meshes** panel. The importer kept the model's vertex colours: the corners blend from one colour to the next. Right drag to orbit the preview and the wheel to zoom.

![The imported cube in the Meshes panel](../../images/editor/tut-model/imported-mesh.png)

## 2. Create a 3D scene

1. Click the **Scene Viewport** tab.
2. Choose **File > New > 3D Scene...**.
3. Type `showroom` as the name, keep the `scenes` folder, and click **Create**.

The scene opens with one entity, `camera`. The grid shows the ground plane.

## 3. Place the model and a light

1. Click **Scene tools...** on the viewport toolbar.
2. Open the **Place mesh** dropdown and choose `assets/mesh/gradient_cube.mesh.json`.
3. Click **Add mesh at view target**. The cube appears at the centre of the view.
4. Click **Add directional light from view**. Without a light the scene is dark, and the lighting modes look alike.

![Scene tools with the imported mesh chosen](../../images/editor/tut-model/place-mesh.png)

Press <kbd>Esc</kbd> to close the popup. In **Entities**, click `gradient_cube`, then click **Frame Selection**. Right drag in the view to orbit until you see three faces of the cube.

![The cube in the new scene, lit with Gouraud lighting](../../images/editor/tut-model/placed-gouraud.png)

## 4. Switch the lighting mode

With `gradient_cube` selected, scroll the inspector to its `MeshRenderer3D` section and click **Advanced / all fields**. The `lighting` dropdown shows **Gouraud**, the default.

![The lighting dropdown open](../../images/editor/tut-model/lighting-dropdown.png)

1. Choose **Flat**. The view redraws at once. Each triangle now has one colour, the average of its three corners, so the smooth gradient becomes solid faces.

   ![The cube with Flat lighting](../../images/editor/tut-model/lighting-flat.png)

2. Choose **Unlit**. The faces keep their averaged colours but no longer get darker away from the light, so every side is equally bright.

   ![The cube with Unlit lighting](../../images/editor/tut-model/lighting-unlit.png)

3. Choose **Gouraud** again. The colours blend smoothly across each face, and the light shades each side.

Use **Gouraud** for smooth gradients and **Flat** for a faceted, low-poly look. **Unlit** suits objects that glow or that should ignore the scene's lights.

## 5. Use a different material

The vertex colours multiply the material's colour and texture. Give the cube the warm, textured material of the workshop's pavilion:

1. Scroll the inspector up to **Material override**. It shows **Primitive materials**, which means the mesh's own materials.
2. Open the dropdown and choose `assets/obj/i62078cb49dd142a7/m3.material.json`.

The cube now takes the material's warm colour and texture, still blended with its vertex colours. Choose **Primitive materials** to go back to the imported material.

To make your own material instead, choose **File > New > Material...**, set its colour, click **Apply Material** and save it with **File > Save Document** (<kbd>Ctrl</kbd>+<kbd>S</kbd>). It then appears in the **Material override** list.

![The cube with the pavilion material as its material override](../../images/editor/tut-model/material-applied.png)

## 6. Save

Choose **File > Save All** (<kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>S</kbd>). The scene is saved to `scenes/showroom.scene`, with the lighting mode and material override on the `gradient_cube` entity.

## Try next

- Import the same model again with a different **Name**, and compare a model with one colour per face: the importer turns those into separate materials instead of per-vertex colours.
- Use **Rotate** on the toolbar and drag a ring of the gizmo to turn the cube.
- Click **Preview saved scene** on the menu bar to see the scene in the game player.

Every import option is described in [Meshes and model import](../meshes-import.md), and the lighting modes and materials in [3D scenes](../three-d.md#lighting).
