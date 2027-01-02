---
title: Interface overview
order: 10
summary: The editor window, its three docks, the menu bar, per-project layout and keyboard shortcuts.
---

The editor is a single window. A menu bar runs along the top, and the space below it is split into three docks. Each dock holds a row of tabs, and each tab is a panel.

<!-- shot: editor/interface-overview.png | the whole editor window: Scene Viewport with the garden in the main dock, Entities, Prefabs and Layers tabs on the right, Project Files and Tilesets at the bottom, Run and Live Run on the menu bar; examples/garden-walk, scenes/main.scene open, nothing selected -->

## Docks and panels

| Dock | Position | Panels it holds by default |
| --- | --- | --- |
| Main | Top left, the largest area | Scene Viewport, Meshes, Sprites, Documents, UI, Audio, Input, VFX, Images, Fonts |
| Right | Right side | Entities, Prefabs, Layers, Live |
| Bottom | Below the main dock | Project Files, Tilesets, Tools |

A project opened for the first time shows **Scene Viewport** in the main dock, **Entities** in the right dock and **Project Files** in the bottom dock. The other panels start closed. **Scene Viewport** shows the startup scene.

Any panel can live in any dock:

- Click the **+** at the end of a dock's tab row to open a panel in that dock. If the panel is already open in another dock, it moves here. Panels already open in this dock are shown checked and greyed out.
- Drag a tab along its own tab row to reorder it, or drop it on another dock to move it there. Dropping it outside the docks leaves it where it was.
- Click the **x** on a tab to close the panel. Reopen it with **+**.
- Drag the divider between two docks to resize them.

![The + menu of the main dock lists every panel](../images/editor/dock-add-panel.png)

**View > Right panel** and **View > Bottom panel** hide or show a whole dock. Hiding a dock does not close its panels; showing it again restores them. Showing an empty right dock opens **Entities**, and showing an empty bottom dock opens **Project Files**.

<!-- shot: editor/menu-view.png | the View menu open with Dark Mode, Right panel, Bottom panel and Viewport resolution; examples/garden-walk -->

Several panels follow the active scene rather than the visible tab. **Entities**, **Prefabs** and **Layers** always show the scene or map that was last active in **Scene Viewport**, even while another panel, such as **Sprites**, is showing in the main dock.

## Per-project layout

The editor saves the layout of each project in `.editor-layout.json` at the project root. It records which panels are open and in which dock, the dock sizes, the active main tab, and the scenes, documents, tilesets, sprites and meshes that were open. The file is written about once a second while the layout changes, and is read the next time you open the project. Files listed in it that no longer exist are skipped.

The layout is not project data. New projects list `.editor-layout.json` in `.gitignore`. Delete the file (with the project closed) to return to the default layout.

## Menu bar

<!-- shot: editor/menu-file-new.png | the File menu with the New submenu open, Collision Categories... visible; examples/garden-walk -->

| Menu | Contents |
| --- | --- |
| **File** | **New Project...** and **Open Project...** (Windows), **New** (2D Scene, 3D Scene, Tilemap, UI layout, Audio cue file, Input bindings, VFX / particles, Material), **Import** (Model, Tiled Map, Font), **Open File...**, Save for the active file, **Save All**, Revert for the active file, **Safety Copies**, **Project Rendering**, **3D Game**, **Startup Scene**, **Collision Categories...**, **Attach to Running Game...**, **Reconfigure** (once the project has a build folder) and **Exit**. |
| **Edit** | Undo and redo for the panel you last worked in. The label names what will be undone and the file, for example **Undo Map Edit (main.map)** or **Undo Sprite Edit**. **Undo Project Rename** and **Redo Project Rename** step across project-wide key renames. |
| **View** | **Dark Mode**, **Right panel**, **Bottom panel** and **Viewport resolution** (3D views). |
| **Shortcuts** | **Frame Selection** chooses the letter key that frames the selection. **Pan + left drag** chooses the modifier (Shift, Space or Alt) that turns a left drag into a pan. These choices last for the current session. |
| **Game** | **Refresh entities**, **Pause**, **Step 10 ms**, **Resume** and **Disconnect** for a connected game. See [Pause, step and stop](play-and-build.md#pause-step-and-stop). |
| Launch items | **Preview** (**Restart Preview** while it runs), **Play**, **Run**, **Live Run** and **Stop**. Only the items that the project supports and that you can use right now are shown. See [Play, preview and build](play-and-build.md). |

The text after the launch items shows the connection state (**Disconnected**, **Connecting...**, **Connected to** a game, **Running** or **Paused**), or the project status while a build or launch is in progress. A failure is orange: click it to open the log. See [Status](play-and-build.md#status).

The Save item names the kind of file and the file it will save, for example **Save Scene (main.scene)**, **Save Tileset (...)**, **Save Effect (...)** or **Save Document (warm.material.json)**. In a scene viewport tab where both the scene and its map have changes it reads **Save Scene and Map (main.scene, main.map)**. Hover it to see the exact file paths.

Save, Revert, Undo and Redo act on the last panel that edits files and received a click or keyboard focus (Scene Viewport, Entities, Prefabs, Layers, Sprites, Tilesets, Documents, UI, Audio, Input or VFX). Clicking Project Files, Images, Fonts, Meshes, Live or Tools does not change that target.

## Theme

**View > Dark Mode** switches between the dark and the light theme. The choice applies to every project and is remembered across restarts. On Windows it is stored in `%APPDATA%\32blit\Editor\theme.txt`, not in the project. The screenshots in this manual use the dark theme.

## Notices and errors

The editor reports problems where they happen rather than in a separate window:

- A panel shows a short message when its file cannot be loaded or a value cannot be resolved, for example a sprite clip that is missing from its descriptor.
- Invalid values in number boxes stay in the box with a message under it. They are never clamped or silently dropped, and they block saving until you fix or discard them. See [numeric boxes](entities.md#numeric-boxes).
- Menu items that cannot run right now are greyed out. Hover them to see why, for example "Stop or disconnect the game before switching projects."
- Build and game output goes to **Tools > Build / Game Log**. When a build or the game fails, the log opens at the first error. See [Logs, console and live editing](logs-and-console.md).
- When **Preview**, **Run** or **Live Run** cannot save a file, a window lists it with the reason. See [Saving before a start](play-and-build.md#saving-before-a-start).
- A few operations that need a decision, such as deleting a file or closing a tab with unsaved changes, open a small dialog.

## Close the editor

When you close the window, choose **File > Exit**, or create or open another project with unsaved files, the editor lists them and asks:

- **Save All and Close** saves every file. If one cannot be saved, the editor stays open and shows why. **Show** opens that file.
- **Close Without Saving** gives up the changes.
- **Cancel** goes back to the editor.

## Safety copies

While you have unsaved files, the desktop editor keeps copies of them for the case that it crashes, the computer loses power or Windows ends it. It copies a file about 3 seconds after your last change, and about once a minute while you keep working. The menu bar shows the time of the last copy, for example **Safety copy 14:32**, when there is room.

The copies never replace saving. They do not change your project files, the unsaved marks or Undo.

When you open a project after a crash, **Restore unsaved work?** lists every file that has a copy:

<!-- shot: restore-unsaved-work -->

- **Restore** opens the file with the copied work as an unsaved change. One Undo goes back to the file on disk. Save to keep the work.
- **Discard** deletes the copy.
- **Restore All** and **Discard All...** do the same for the whole list.
- **Decide Later** closes the list. **File > Safety Copies > Restore Unsaved Work...** opens it again, and so does the next start.

The list says when the file on disk is newer than the copy or not the version you were editing, for example after a Git pull. Compare the two before you save: saving the restored work replaces the newer file. If the file no longer exists, **Restore** creates it again.

**File > Safety Copies** chooses the longest time between copies, or **Off**. The choice applies to every project.

A copy is deleted when you save or revert the file, undo back to the saved version, or choose **Close Without Saving**. Copies that you never decide about are deleted after 30 days, or earlier when all copies together need more than 256 MB.

The copies are in your user folder, not in the project: `%APPDATA%\32blit\Editor\safety-copies` on Windows and `~/.local/share/32blit/Editor/safety-copies` on Linux. Git, builds, running games and **Project Files** do not see them. A project that you moved or renamed after the crash does not find its copies; move it back to restore them.

These are not in a copy:

- Text in a number box or name box that you have not confirmed with <kbd>Enter</kbd> or by leaving the box. If the file has other changes, the dialog lists the values that the editor did not accept, so you can type them again.
- Choices in open dialogs, such as **Collision Categories...**, and a new audio cue before **Add Cue**.

## Keyboard shortcuts

| Keys | Where | Action |
| --- | --- | --- |
| <kbd>Ctrl</kbd>+<kbd>S</kbd> | Anywhere | Save the active file |
| <kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>S</kbd> | Anywhere | Save All |
| <kbd>Ctrl</kbd>+<kbd>Z</kbd> | Outside text boxes | Undo in the panel you last worked in |
| <kbd>Ctrl</kbd>+<kbd>Y</kbd> or <kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>Z</kbd> | Outside text boxes | Redo in the panel you last worked in |
| <kbd>F</kbd> | Scene Viewport, mesh view | Frame the selection (letter set in **Shortcuts > Frame Selection**) |
| <kbd>Shift</kbd> + left drag | 2D Scene Viewport | Pan (modifier set in **Shortcuts > Pan + left drag**) |
| Middle drag | 2D and 3D views | Pan |
| Mouse wheel | 2D and 3D views, image and UI canvases | Zoom at the cursor (dolly in 3D) |
| <kbd>B</kbd>, <kbd>R</kbd>, <kbd>G</kbd> | 2D Scene Viewport in Paint mode | Pencil, Rect and Fill tools |
| <kbd>E</kbd> | 2D Scene Viewport in Paint mode | Select the eraser |
| <kbd>W</kbd>, <kbd>E</kbd>, <kbd>R</kbd> | 3D Scene Viewport | Move, Rotate and Scale gizmo |
| <kbd>Esc</kbd> | During a 3D gizmo drag, or a key capture in Input | Cancel |
| <kbd>F5</kbd> | With a connected game | Refresh the Live entity list |
| <kbd>Ctrl</kbd> + mouse wheel | Tilesets palette | Change the palette zoom |

The single letter keys only act while the pointer is over the view and no text box has focus. The map tool keys also work from the **Tilesets** panel, so you can pick a tile and press <kbd>B</kbd> at once.

## Undo and redo

Each panel family has its own history: scenes and maps, sprites, tilesets, effects, input bindings, UI layouts, audio cues, materials and text documents. **Edit > Undo** and <kbd>Ctrl</kbd>+<kbd>Z</kbd> act on the panel that has focus. You do not need to save before undoing, and saving does not clear the history.

When an inspector or layer edit is still pending (typed but not applied), the first <kbd>Ctrl</kbd>+<kbd>Z</kbd> discards that pending edit. A second press undoes the last applied change.
