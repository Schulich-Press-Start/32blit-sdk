# 3D Workshop editor test

Original pavilion, doorway, tiled ground and textures. The project is saved data; `Runtime/game.exe` is the generic player, not game-specific compiled code.

Open the folder containing `blit-project.json` in the desktop editor. `scenes/workshop.scene` contains two instances sharing one pavilion resource, a ground plane, a saved camera and two lights. `moving_pavilion` has data-authored angular motion; `quiet_pavilion` stays still. `scenes/closeup.scene` provides a second saved camera scene.

## Try the authoring workflow

1. Open `scenes/workshop.scene`. The 3D viewport is dominant; Inspector and Project Files remain compact and can be hidden with the top toggles.
2. Click a pavilion or select it in Entities. **Frame Selection** or `F` frames it. Right-drag/Alt-left orbits, middle/Shift-drag pans, and the wheel dollies.
3. Toggle **Grid** and **Game frame**. The grid is a metre-scale authoring overlay; it does not use the scene depth buffer. The frame is the game's aspect guide on the authoring camera, not the independently saved camera's exact frustum.
   The compact upper-right XYZ orientation gizmo is independent of object rotation: drag it to orbit the authoring view, or click ±X/±Y/±Z for axis-aligned views. It never edits the object or saved camera.
4. Enable **Gizmo** and choose **Move**, **Rotate** or **Scale**, then drag an arrow, local-axis ring or scale box and use Undo/Redo. Scale's center box changes all axes uniformly. Shift snaps Move to 0.25 world units, Rotate to 15 degrees and Scale to 0.1 multipliers. Escape restores the start. Inspector also exposes XYZ degrees; normalized XYZW quaternion remains the saved representation.
5. In Inspector change position/scale/rotation using the compact, full-width XYZ inputs, then **Apply Transform**. Use Scene tools to place another imported mesh, create a saved camera from the current view, or add a directional/point light. Its disclosure highlights only the Scene tools label, not the neighboring checkboxes. Included component values remain read-only; local entity edits write overrides. Key rename is project-aware and can edit an included definition directly.
6. Save All, close/reopen the scene, and check the same authored values and image.
7. Open **Prefabs** and click **Rename...** beside `pavilion`, defined in `scenes/prefabs.scene`. The dialog starts with `pavilion` and identifies that source. Try `workshop_pavilion`, then **Save All & Rename**. Both workshop instances and the closed `scenes/closeup.scene` retain valid prefab bases; meshes/materials and their filenames remain unchanged. **Preview Viewport** now works with the renamed saved data.
8. Select `quiet_pavilion` in **Entities**, click **Rename...**, and try `moving_pavilion` to see collision feedback, then choose an unused key. The default display/runtime name follows the entity key; custom names are preserved. **Edit → Undo Project Rename** / **Redo Project Rename** restores all saved definitions/references and the associated scene history. Undo subsequent affected scene edits, then **Save All** if any scene remains unsaved (including when undoing an already saved edit). Restore the boundary's exact saved bytes if later formatting/external changes produce a conflict. Cancel or leave the key unchanged to avoid a save/history boundary.

## Try Preview Viewport / Pause / Step

- **Preview Viewport** launches the selected saved scene in the generic player, even when it differs from the manifest startup scene. It does not compile your project.
- Use **Game → Pause**, **Step 10 ms**, then **Resume**. Paused redraws do not advance motion. One Step advances the simulation by 10 ms.
- **Stop** terminates the external player and disconnects Live. Authoring values, selection, undo history and dirty state are separate from runtime values.

## Try importing and safe reimport

Use **File → Import OBJ…** with `sources/pavilion.obj` and a new output such as `assets/mesh/pavilion-copy.mesh.json`. Open a `.mesh.json` in Project Files for its shared-renderer preview. You can drag it into a 3D scene.

Edit the original OBJ/MTL or recorded editable snapshot, save it, then choose **Reimport OBJ** in the mesh workspace. The doorway is a genuine opening with a recessed door and jambs, not a panel nearly coplanar with an uncut wall. Changing roof height is an easy geometry test.

Reimport authenticates ownership with a per-user key outside the project. Same-user/workstation copies remain reimportable. A foreign workstation/user, unsigned sidecar or lost key requires importing to a new output. Never ship the private key. Externally edited generated outputs are refused instead of overwritten.

Invalid/non-POT/transparent textures, unsupported source features, malformed descriptors and collisions produce diagnostics. Failed preparation/reimport retains the previous valid scene or output. Saved mesh/material/texture references are protected from deletion through the editor.

## Performance diagnostics

Set `BLIT_EDITOR_PROFILE=1` before launching the editor to log one-second averages for UI, CPU rasterization, upload, draw and presentation. Native presentation is nonblocking with a paced editor loop; unchanged previews reuse their prepared resources and image. Render buffers remain fixed to the compiled profile; authoring projection follows the viewport aspect so full-space display does not distort models.

Browser authoring still builds, but native 3D rendering/placement/gizmos and external Play are explicitly desktop-only. Physical-board display/performance is not claimed by this test project.
