---
title: Project Files and Documents
order: 30
summary: Browse the project tree, open files in the right panel, copy, paste and delete files, and edit text files.
---

## Project Files

**Project Files** shows the project as a collapsible tree under **Project root**. Click a file to open it in the panel that edits that type:

| File | Opens in |
| --- | --- |
| `.scene`, `.map` | [Scene Viewport](scene-viewport.md) |
| `.tileset.json` | Tilesets |
| `.sprite.json` | Sprites |
| `.png` | Images |
| `.font` | Fonts |
| `.ui.json` | UI |
| `.audio.json` | Audio |
| `.vfx.json` | VFX |
| `.bindings` | Input |
| `.mesh.json` | Meshes |
| Other text files (`.json`, `.cpp`, `.hpp`, `.txt`, `.md`, `.cmake`, `.obj`, `.mtl` and similar) | [Documents](#documents) |

Files the editor cannot open, such as JPEG, WAV, glTF and FBX sources, are listed in grey. Hidden files and folders (names starting with `.`) and build folders (`build`, `build-*`, `cmake-build-*`, `CMakeFiles`, `_deps`, `__pycache__`) are not listed. **File > Open File...** opens a file by path with the same routing.

On Windows the tree updates by itself when another program adds, renames or removes files in the project. Click **Refresh files** if it does not, or on Linux. Click it also after another program changed a mesh, material or texture: the 3D views then read their files again. Your selection and unsaved work stay.

You can drag some files from the tree into a view:

- Drag a `.sprite.json` onto a 2D scene in **Scene Viewport** to place an entity with `Transform2D` and `Sprite`. See [Place a sprite](entities.md#place-a-sprite-by-dragging).
- Drag a `.mesh.json` onto a 3D scene to place the mesh on the ground at the centre of the view. See [Place objects](three-d.md#place-objects).

### Copy, paste and delete

Right-click a file or folder to open its context menu.

![The Project Files context menu on the assets folder](../images/editor/project-files-context.png)

- **Copy** remembers the path.
- **Paste** (folders and **Project root** only) copies the remembered file or folder into this folder. Paste never replaces an existing path. Copying a native `.map` also copies its `.map.json` and `.map.props` companions when they exist, and checks every destination before it copies anything.
- **Delete...** asks for confirmation, then deletes the file or folder permanently. Deleting a folder includes all of its contents, including files the tree does not show. Close any asset that uses the file before you delete it. The editor refuses to delete a file that is open or that a saved scene uses.

## Asset folders

When you create an asset, the editor suggests a conventional folder and an unused name. The folder is created if it does not exist.

| Asset | Suggested folder |
| --- | --- |
| Sprite descriptors | `assets/sprite/` |
| Tilesets | `assets/tileset/` |
| Imported meshes | `assets/mesh/` |
| UI layouts | `assets/ui/` |
| Audio cue files and WAV sources | `assets/audio/` |
| Effects | `assets/vfx/` |
| Imported fonts | `assets/font/` |

The name field starts selected, so you can type a replacement at once. You can also type a complete project-relative path to put the file elsewhere. If the suggested name is taken, the editor adds `-2`, `-3` and so on. Moving existing assets is up to you: the editor does not rewrite references when files move.

## Documents

**Documents** edits any text file that has no dedicated panel, for example `blit-project.json`, `CMakeLists.txt`, `game.cpp` or a `.map.json` sidecar. Each open file has its own tab.

![Documents editing blit-project.json](../images/editor/documents-panel.png)

- The editor shows line numbers, highlights the active line, and shows the caret's line and column under the text.
- An unsaved file is marked on its tab. Press <kbd>Ctrl</kbd>+<kbd>S</kbd>, click **Save** or choose **File > Save Document**. **Save All** includes open documents.
- If the file changed on disk after you opened it, saving refuses to overwrite it, so changes made by another program are never lost.
- Opening a scene in **Documents** or **Scene Viewport** does not change the startup scene. Use **File > Startup Scene** for that.
