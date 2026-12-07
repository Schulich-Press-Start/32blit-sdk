# 32blit Editor Guide

The optional desktop editor lets you author scenes and maps without running the game and tune temporary values while playtesting. Game builds use the same source files whether or not you open the editor.

From the SDK root on Windows:

```powershell
cmake -S editor -B build-editor "-DSDL2_DIR=$PWD/vs/sdl/SDL2-2.28.5/cmake"
cmake --build build-editor --config Release
.\build-editor\Release\32blit-editor.exe --project ..\32blit-platformer
```

On Linux, use the same configure and build commands without `SDL2_DIR` if SDL2 development files are installed, then run `./build-editor/32blit-editor`. CMake downloads pinned ImGui, nlohmann/json, and stb sources. The scene runtime shares the nlohmann/json and stb pins when their headers are not vendored.

The desktop editor uses the operating system's standard title bar and window controls. On Windows it requests per-monitor DPI awareness and rebuilds its font atlas when the window's DPI changes. The **File** menu lives inside the editor, below the native title bar.

Use **View → Dark Mode** in the top menu bar to switch the workspace to dark colors. Uncheck it to return to the default light theme. The desktop editor remembers this choice across projects and restarts; on Windows it stores `dark` or `light` in `%APPDATA%\32blit\Editor\theme.txt`, not in your project. The browser editor keeps the choice for the current session.

## Run the browser editor

With the Emscripten SDK activated, build the same editor for WebAssembly from the SDK root:

```sh
emcmake cmake -S editor -B build-editor-web -DCMAKE_BUILD_TYPE=Release
cmake --build build-editor-web --target 32blit-editor-web
python3 -m http.server 8080 --directory build-editor-web
```

Open `http://localhost:8080/32blit-editor-web.html`. **New Project** in the browser creates an authoring project with `blit-project.json`, a built-in component registry, and `scenes/main.scene`. Unlike the native Windows starter, it has no game source, player, or build configuration.

To open an existing project, use **Import Project ZIP**. Put `blit-project.json` at the archive root or in a single enclosing project folder. Include the scenes, maps and their sidecars, tileset descriptors, and PNGs. For scene authoring, include the exported component registry: the manifest’s `registry` path, root `registry.json`, or the registry in the manifest’s configured build directory.

Use **File → Save All**, then **Export Project ZIP**. The browser shows **Exporting project ZIP…** while it packages the saved files. The browser working copy is in memory; save does not update the original ZIP, and reloading the page loses the working copy. Extract the exported ZIP to open it with the native editor. Browser builds do not launch games, run CMake, or connect to Live; no local helper is required for authoring.

## Start a new game on Windows

1. Extract the **whole** editor kit. Start `Editor/32blit-editor.exe`, choose **File → New Project...**, enter a project name, and click **Create...**. Pick any writable parent folder. The editor creates and opens a new child folder; it won't overwrite a project.
2. The project starts empty: `assets/`, `scenes/main.scene`, a built-in `registry.json`, and `blit-project.json` pointing to that scene. `game.cpp`, `CMakeLists.txt`, and `CMakePresets.json` are the source of a runnable game, not files you need to write to see your artwork. There are no Pong actors, rules, or required filenames for your sprites.
3. Add a `Transform2D` and `Sprite` to an entity, or create `scenes/main.map` and paint layers (see below). **File → Save All**, then **Preview Viewport**. The kit's prebuilt player reads the project's saved data, animates sprites, and draws the map. An empty scene is a blank game window. After saving another edit, use **Restart Viewport Preview** to see it in the running preview.

New Project copies `Editor/SceneStarter/{game.cpp,CMakeLists.txt,CMakePresets.json}` and `Editor/SceneStarter/Runtime/` (the generic `game.exe` and its DLLs). It does not copy a reference game. A developer build without `SceneStarter` uses the SDK's `templates/scene-game` for the three source files; without a prebuilt runtime it offers **Build & Run**, not a compiler-free preview. To provide **Preview Viewport** in that editor, place the complete kit `SceneStarter` next to its executable before creating a project.

## Playtest and build

Open a trusted project with **File → Open Project...** on Windows, or pass `--project <folder>` to the desktop editor. Choose the folder containing `blit-project.json`. Save or discard changes, stop the game, and disconnect Live before switching projects.

| Top-bar action | What runs |
| --- | --- |
| **Preview Viewport** | The generic player at the platform's `preview_exe`, with the project as its working directory and the selected saved scene passed through `--launch_path`. It supports native built-in 2D/3D components, not game-specific C++. The preview build exposes local Pause/Step controls. |
| **Restart Viewport Preview** | Stops the editor-managed generic player and launches the same saved selection again. Save All first; authoring state and history remain separate. |
| **Build & Run** | CMake configures the project's platform preset, builds its `target` in Debug, then runs the manifest's `exe` from the project folder. Choose this for rules written in C++ **even when Preview Viewport is available**. A failed build does not fall back to the preview. |
| **Play** | For an existing project with `windows.play_exe`, runs that project's packaged game without rebuilding it. |
| **Dev** | Configures the project, then starts the installed `blit dev` CLI with build-on-save. It watches the startup scene and its associated map for reload; optional `scene_watch` paths add dependencies. |
| **Stop** | Ends the editor-managed game or watcher. Close independent watchers before sharing a Dev build folder. |

**File → Save All** before **Preview Viewport**, **Restart Viewport Preview**, or **Build & Run**. These actions do not save for you. For configuration, build, and game output, open **Tools → Build / Game Log**. **File → Reconfigure** configures without launching.

The log follows running command output while scrolled to the bottom. Scroll up to read earlier output without jumping; scroll to the bottom to resume following.

Native SDL games configure stdout as unbuffered before `init()`, including Release builds, so ordinary `printf` output appears in **Build / Game Log** while the game remains open; no game-side `fflush(stdout)` is required. Rebuild an older executable with the updated SDK to get this behavior.


**Building outside the kit.** Install CMake and a desktop C++ toolchain ([Windows source build](../docs/SourceBuild.md)). The new project's `windows` preset uses the default CMake generator. The editor makes the kit's sibling `32blit-sdk` (or its development checkout) available to CMake unless you set `32BLIT_DIR` yourself. An extracted project's source contains no absolute SDK path. From its folder you can instead configure once with the SDK of your choice:

```powershell
cmake --preset windows "-D32BLIT_DIR=C:/path/to/32blit-sdk"
cmake --build build-windows --config Debug --target game
```

For MSYS2 GCC/Ninja, use the `windows-mingw` preset from a UCRT64 environment with the matching toolchain and SDL libraries. To use that toolchain in the editor, set `windows.preset` to `windows-mingw`, `windows.build_dir` to `build-mingw`, and `windows.exe` to `build-mingw/Debug/game.exe` in `blit-project.json`, then launch the editor from that environment and reopen the project. Use separate build folders for different generators. On Linux the starter uses the `linux` preset and `build-linux/game`.

**Sharing a game.** Build the `game` target and distribute the executable **together with** its runtime libraries and its sibling `data/` directory, preserving that layout. The scene-game build stages authored data automatically; importing a sprite or map does not require editing a CMake asset list. No editor, checkout, or compiler is needed to play a distributed build. To share an *editable* project instead, include its manifest, source, registry, `scenes/`, `assets/`, and `Runtime/` if provided.

## Author a 3D scene

The desktop **3D Viewport** renders the same `BlitScene3D`/Pip3D resources as the generic player. Inspector and Project Files remain compact; the top toggles can hide them. Creation controls are collapsed under **Scene tools**, not stacked over the image. The authoring view fills the available rectangle with a matching camera projection aspect; the optional game-frame border shows the game aspect without hiding the world outside it.

**File → Project Rendering → 3D Resolution** chooses **Build default**, 160x120, 320x240, 480x272 or 640x480 for the game and **Preview Viewport**. Save All and stop the game first. The choice is saved as `render3d` in `blit-project.json`; the next **Build & Run** reconfigures at that size, and **Preview Viewport** launches the matching generic player listed under the platform's `preview_profiles` (for example `Runtime/profiles/640x480/game.exe`). Both open a window whose emulated panel matches the chosen size. The game-frame guide follows the chosen aspect; the authoring raster and editor window size are independent of it.

The same **Project Rendering** menu saves **Render target (FPS)** (1–240, default 60) and opt-in **Motion interpolation** (default off) as root `render_fps` and `motion_interpolation` fields. These controls also work in the browser editor's exported project. Restart **Play**, **Dev**, or **Preview Viewport** to apply saved changes; they do not reconfigure a running player or the authoring viewport. The simulation remains at 100 Hz, and a target is not a guarantee of device rendering speed.

**Mesh Renderer** exposes **lighting** (Unlit / Flat / Gouraud), **texture_mapping** (Perspective / Affine), **filter** (Nearest / PixelArt), and **Double sided**. Defaults remain Gouraud, Perspective, Nearest, and double-sided. PixelArt smooths footprint-sized bands at texture boundaries rather than blurring entire texels. Uncheck Double sided to cull back-facing triangles. Use **Apply Mesh / Material** on native 3D entities; prefabs and the ordinary/browser component inspector use the same named choices and numeric saved values. Custom uint32-backed enum fields can supply named choices through registry metadata; older registries retain native built-in choices.

Use **File → Import OBJ…** for static OBJ/MTL with supported opaque PNG/JPEG textures. Open a `.mesh.json` in **Meshes**, then drag it into the 3D scene or use **Scene tools → Place mesh**. Materials open with RGB/texture controls; source JSON remains available. Saved references prevent deletion of required mesh/material/texture files. Reimport verifies authenticated ownership and refuses external output edits; see [SDK 3D conventions](../docs/SDKConventions.md#saved-3d-project-data).

Click geometry or select an entity in Inspector. **Frame Selection** or `F` frames it. Right-drag/Alt-left orbits, middle/Shift-drag pans, and the wheel dollies. The compact upper-right XYZ gizmo controls the authoring camera only: drag to orbit or click ±axes for side, top/bottom and front/back views. Enable **Gizmo** and choose **Move**, **Rotate** or **Scale** beside it. Move uses world XYZ arrows; Rotate and Scale use local axes; Scale's center box changes all three axes uniformly. A completed drag is one Undo step, Escape cancels, and Shift snaps Move to 0.25 world units, Rotate to 15 degrees or Scale to 0.1 multipliers. Inspector stores local position, normalized XYZW rotation and positive XYZ scale. The **Scene tools** disclosure highlights only its own label, separately from Grid, Gizmo and Game frame controls.

Add `Parent3D` and set `parent=@entity_key` to author a hierarchy. Moving a parent moves its descendants; child gizmos write local values through the parent basis. The original [Physics Workshop](../examples/three-d-physics-workshop/README.md) demonstrates static parented geometry, all five collider shapes, joints and a rope. Physics fields use the ordinary component inspector; invalid collider scale or unsupported dynamic parenting is reported rather than silently approximated.

For ground-projected model shadows, enable **cast_shadows** on each `MeshRenderer3D` caster and on the directional `Light3D`; set the light's **shadow_plane_y** and **shadow_opacity**. Aim the light downward. Shadows default off, project only onto a horizontal plane and retain foreground depth occlusion; point lights and sprites do not cast them.

Add `Sprite3D` alongside `Transform3D` to place an animated PNG in the world. `asset` is the existing `.sprite.json` descriptor stem (for example `assets/sprite/lantern`); `clip` names a saved clip. `billboard` selects Fixed (`0`), Axial Y (`1`), or Camera (`2`). Width/height use world units; pivot Y `0` anchors the feet. `flip_x` mirrors the selected atlas frame. Rectangular cells and NPOT sheets keep their original pixels; transparent padding and holes do not become opaque black. Cutout (`blend=0`) shares depth with meshes; Alpha (`blend=1`) is sorted back-to-front with mesh depth testing and no depth writes. Intersecting translucent quads retain object-sorted transparency limitations. A sprite is visual only: add a separate `Collider3D` and `RigidBody3D` when collision is needed. **Sampling** chooses **Nearest** (`filter=0`) or **Pixel-art footprint** (`filter=1`). Nearest is crisp only at a whole number of screen pixels per sprite pixel; the footprint filter keeps small details in proportion at any size but softens edges. For crisp characters in perspective, game code sizes and snaps their cards to whole pixels and keeps Nearest (see [SDK conventions](../docs/SDKConventions.md)).

`Ui3D` references an existing `.ui.json` layout, with pixel resolution taken from the layout and world size/pivot/facing authored on the component. In a running game, `GameScene3D::pointer` maps logical framebuffer input onto the depth-tested panel and returns a `Ui3DAction`; game code owns the action IDs. Press and release on the same unobscured button activates it; leaving or losing pointer focus cancels. Keyboard/controller navigation uses `Scene3D::navigate_ui`. The authoring viewport still selects and edits objects; **Preview Viewport** launches the selected **saved** scene in the external generic player rather than playing unsaved authoring state. A screen-space `UiScreen` HUD is drawn after the 3D scene to remain on top.

For full-screen menus over the world, choose a layout under **Scene tools → UI layout** and **Add Screen UI**. This adds an entity with a `ScreenUi` component: visible, modal and dimming the world by default. Uncheck `visible` to open it from code, or set `menu_toggles` to open it with MENU. With **Screen UI** checked in the viewport toolbar, visible layouts, and the selected one even when hidden, appear inside the game-frame guide exactly as the game draws them. **Preview Viewport** and **Build & Run** show them too; see [Scene-authored menus](../docs/SDKConventions.md#scene-authored-menus-screenui) for the game-side API.

The original [Sprite Lantern Workshop](../examples/three-d-sprite-workshop/) contains two transparent 90 × 40 PNG atlases with 30 × 20 cells, named `idle`/`wave` clips, opaque-black artwork, all three facing modes, a moving parent, mesh occluders, a separate courier collider, an interactive world panel, a screen HUD and a full-screen pause menu (`pause_menu`, a `ScreenUi`). **Build & Run** adds A/clip, B/flip, Y/facing and D-pad/X panel controls; MENU opens the pause menu, which dims and pauses the world and acts on Resume, Clip, Flip, Facing and Reset. Compiler-free **Preview Viewport** loads the saved components and opens the same pause menu with MENU, printing button IDs, but does not run that game's custom action handlers or HUD. Its `scenes/closeup.scene` provides a second saved selection with near-plane-crossing sprite geometry. The manifest keeps the actual generic player at `Runtime/player/game.exe` separate from the custom game installed to `Runtime/bin/game.exe`; neither path represents a supplied binary until its real build is installed.

The grid is a metre-scale authoring overlay, not depth-tested game geometry. Navigation is independent of the saved Camera3D; **Camera From View** explicitly writes a saved camera. A saved scene can add directional/point lights and Motion3D. **Game → Pause**, **Step 10 ms**, **Resume** operate the real external player. Stop does not copy runtime state into authoring documents.

Native editor presentation is nonblocking and paced; unchanged 3D resources/images stay cached. `BLIT_EDITOR_PROFILE=1` logs UI/raster/upload/draw/presentation timing. Browser 2D authoring remains available, but native 3D rendering/gizmos/import and external Play are not advertised as browser operations.

Scene authoring keeps the 256-object/16-source caps, but derives component/field capacity from the loaded registry instead of imposing the smaller 2D parser budget on 3D scenes. This includes custom-component fields. Undo/redo snapshots store used records only and restore the full editing capacity.

The original [3D Workshop test project](../examples/three-d-workshop/README.md) exercises this workflow without compiling project-specific C++.

## Arrange the editor

**Project Files** shows relevant files in a collapsible tree rooted at the project. Open a `.scene` or `.map` in **2D Viewport**, a `.tileset.json` in **Tilesets**, a PNG in **Images**, or a `.font` in **Fonts**. The read-only **Images** and **Fonts** panels start closed. **File → Open File…** uses the same routing. Hidden directories, common build folders, and unsupported extensions are skipped. Other assets are listed without a preview.
  Right-click files or folders to **Copy**, **Paste** into a folder or the project root, or **Delete**. Paste never replaces an existing path. Deletion is permanent and requires confirmation; close affected assets before deleting them.
  Open `assets/input.bindings` in **Documents** to edit a game's keyboard and gamepad bindings. Save, then relaunch the game to apply changes.

The editor defaults new sprite descriptors to `assets/sprite/`, tilesets to `assets/tileset/`, UI layouts to `assets/ui/`, effects to `assets/vfx/`, and imported fonts to `assets/font/`. Those folders are created as needed; you can choose a different existing project folder. Project PNGs stay in place, while importing an external sprite or tileset PNG copies it beside the new descriptor by default. Existing project-relative asset references work unchanged.

**Documents** is for text files without a dedicated workspace and starts with `CMakeLists.txt`. Text tabs are editable and show line numbers, the active line, and the caret’s line and column. Press **Ctrl+S** or choose **File → Save Document**. Unsaved text is marked on the tab and included in **Save All**. If a file changed on disk after opening, save refuses to overwrite it. Opening a document or scene tab does not change the startup scene for Play.

The main dock starts with **2D Viewport**, **Sprites**, **Documents**, **UI**, **Audio**, and **VFX**. Opening a `.sprite.json`, `.ui.json`, `.audio.json`, or `.vfx.json` selects its dedicated tab. The right dock starts with **Entities**, **Prefabs**, and **Layers**; the desktop build also shows **Live** there and **Tools** in the bottom dock.

Each dock's **+** opens or moves a panel into that dock, even if it is empty. Drag a tab within a dock to reorder it or onto another dock to move it. Dropping outside the docks leaves it in place. Drag the dividers to resize the docks. Dock layout and open tabs reset when the editor closes.

## Author a UI layout

Choose **File → New UI Layout…** or open an existing `.ui.json` from **Project Files**. In **UI**, use **Add Widget** for a panel, label, or button. Left-drag a widget to move it, scroll to zoom at the cursor, middle-drag to pan, and click **Fit View** to reset the view. Select a widget on the canvas or in the picker to edit its exact bounds, text, and **Layer**. Lower layers draw in front; widgets on the same layer draw in the order they appear in the layout. A button can be disabled or marked **Initial focus**. **Show Text** opens the same asset as JSON; save and relaunch the game to see your changes.

Under **Style**, edit **Fill color**, **Border color**, and (for labels and buttons) **Text color**. Each has its own alpha (**A**): `0` is transparent and `255` is opaque. Use **Reset** to restore that color's default. A focused button keeps its focus outline so a transparent border doesn't hide controller focus.

Use **Font** to choose a packed `.font` file inside the project, or **Built-in (minimal_font)** to clear the selection. Labels and buttons preview the actual bitmap glyphs. **Fonts** imports update the picker automatically. After adding or replacing a font outside the editor, click **Refresh files** in **Project Files**. The editor reports missing or malformed fonts; a failed picker choice leaves the layout unchanged.

Enable **Wrap text** on a label or button to fit words to its inner width. The preview uses the same font and line breaks as the game. If the text still clips, increase the widget’s size; the inspector warns rather than resizing it automatically.

Try `assets/pause.ui.json` in Garden Walk. Open the pause menu with **Esc** or controller **Start**, move focus with the arrow keys or D-pad, and activate with **Enter** or controller **A**. The layout owns the button IDs and appearance; game code decides what each ID does.

## Preview and import bitmap fonts

Open a `.font` in **Project Files**, such as Garden Walk's `assets/font/garden.font`. The read-only **Fonts** panel shows the cell size, line spacing, an editable sample rendered in that font, and an ASCII 32–127 glyph grid. Hover a cell to see its character code and advance. Editing the sample does not change the font file.

1. Put a PNG sheet in the project. Arrange fixed-size frames left to right, then top to bottom, starting with **space** (32) and ending with **DEL** (127). Keep a cell for each code, even if blank. Use a transparent background: pixels with alpha 128 or greater become ink; RGB is ignored. The PNG limit is 2048 × 2048 pixels and 16 MiB.
2. Choose **File → Import Font…** (or **Import Font…** in **Fonts**). Select the project **PNG sheet** and enter **Frame width / height** (1–255 pixels). If the sheet has gutters between frames, enter **Sheet gap X / Y**. The frames and gaps must fit the sheet exactly without an outer margin. Cells beyond the first 96 are ignored.
3. Set **Glyph spacing** (extra pixels after each glyph; frame width plus spacing must be at most 255) and **Line spacing** (0–255 extra pixels after each line).
4. Review **Font file**, which defaults to `assets/font/<png-name>.font`, and click **Import**. This creates a new packed `.font` and previews it. It never overwrites an existing file and does not modify the PNG. Choose the generated file from the UI layout's **Font** picker and save the layout. No TrueType conversion tools are needed.

## Author audio cues

Put short WAVs and a `.audio.json` file in the project. Start a new descriptor with `{}` or open Garden Walk's `assets/menu.audio.json` from **Project Files**. In **Audio**, select a cue or choose **New Cue**, then pick a project WAV. **Play Preview** auditions the selection in the desktop editor before you commit it. Choose **Apply Changes** or **Add Cue**, save with **Ctrl+S**, and relaunch the game. The game plays cues by ID, so changing a cue's WAV needs no C++ changes.

Garden Walk plays sounds when pause-menu focus moves or an item is activated. Try **Save checkpoint** in the shed, then relaunch and choose **Restore checkpoint** to return to its authored arrival marker.

## Entities, components, and prefabs

- An **entity** is one object placed in a scene or spawned by game code. At runtime, the `World` identifies it by an entity handle. The scene key identifies the authored object; the name is what `world.find()` looks up. The editor uses the key as the name for new entities.
- A **component** holds data. Built-ins include `Name`, `Transform2D`, `Sprite`, `BoxCollider2D`, and `Camera2D`. Games can register their own types with `SDK_COMPONENT`. Adding a component makes its data available to game code; it does not attach behavior by itself.
- A **prefab** is an optional recipe for an entity's starting components and values. It has a key but no runtime handle. Each placement creates a separate entity. If you only need one instance, you can skip the prefab.

### Create a one-off entity

1. In **Entities → Add Entity**, enter the key `level_exit`, leave **Prefab** set to **None**, and click **Create**.
2. Select `level_exit`, choose **Add Component → Transform2D**, set `x` and `y`, and use **File → Save Scene**.
3. After loading the scene in C++, look up the entity and check for the component before using it:

   ```cpp
   if (const auto exit = world.find("level_exit")) {
       if (const auto *position = world.get<sdk::Transform2D>(exit)) {
           // Use position->x and position->y in your level-exit logic.
       }
   }
   ```

   The same setup can be written by hand in the scene:

   ```text
   entity level_exit
     Transform2D x=100 y=40
   ```

### Reuse a setup with a prefab

In **Prefabs → Add Prefab**, create `crate`, then choose **Add Component → Transform2D**. The dialog shows known runtime defaults. Check fields to set prefab values, such as `y=40`; leave other fields unchecked to use their runtime defaults. In **Entities → Add Entity**, select `crate` to create instances. An entity override wins over the prefab value, which wins over the C++ default. **Reset** removes a local field override. Use **Live** to try values without saving them back.

For `Sprite`, pick an imported descriptor in **asset** and then a named animation in **clip**. The clip list uses the entity's effective asset, including an asset inherited from its prefab. A blank clip uses the descriptor default; **Edit text → Reset** instead removes a local override so the prefab can supply the value. Missing values stay visible so you can repair them without losing the authored value. Use **Save All** to commit changes.

Set **flip_x** on a Sprite to mirror its current frame horizontally without a second sheet or clip. The 2D Viewport and the running game honor the same setting.

For a game-defined `Door` with string fields `scene` and `arrival`, choose the destination `.scene` and a named entity with `Transform2D` from that saved scene. Save destination edits before selecting a marker. The picker only writes data: **Build & Run** is required to try the game's door behavior, and a `BoxCollider2D` alone does not switch scenes.

### Rename an entity or prefab key

In the native editor, select an entity and click **Rename...**, or use **Rename...** beside a prefab tree row (collapsed rows work too). The dialog shows the existing key and its defining source, including read-only includes, and starts with the current key. Enter a replacement and choose **Save All & Rename**. It saves all open editors before updating the definition and saved scene references throughout the project, including unopened scenes. An included prefab can be renamed directly without opening its source first. Invalid keys, same-namespace collisions, ambiguous include bindings, failed saves and external file changes are reported rather than truncated or overwritten. Cancel and an unchanged key do not save or create history.

Entity keys and prefab keys have separate namespaces. Renaming an entity also updates its default runtime/display Name; an explicitly customized Name is preserved. Typed entity references and prefab bases are updated, but literal string fields, C++ symbols/string lookups, assets and filenames are not. Update game-specific `world.find("old_name")` lookups yourself if they use the renamed default Name. Save and reopen, or **Preview Viewport**, to use the renamed saved data; a running player keeps its already loaded scene until restarted.

Use **Edit → Undo Project Rename** and **Redo Project Rename** for the project-wide saved operation. These are explicit history boundaries, separate from Ctrl+Z scene edits. Undo later edits in every affected scene, then **Save All** if a scene remains unsaved, before crossing a boundary. In particular, undoing edits that were already saved leaves the restored scene dirty until you save it again. The exact boundary's saved bytes must also be restored; subsequent formatting or external changes can still cause a conflict. Earlier scene undo/redo histories are parked, not erased, and restored when you undo the rename; redo restores the renamed branch and its history. Unrelated scene/map histories stay active. Open views retain selection and refresh their references/resources, and clean text tabs refresh too. Externally changed files or incompatible saved dependencies cause a conflict instead of losing subsequent work. Project rename history lasts for the current editor session.


## Author a scene without running the game

**2D Viewport** opens the configured scene at startup. Open `.scene` and `.map` files from **Project Files** as tabs in the same viewport, or use the viewport tab strip’s **+** to create either. A `.map` tab works without a scene or component registry. **Entities** and **Prefabs** follow the active scene; **Layers** follows the active map. Reopen **2D Viewport** from a dock’s **+** to resume editing if the panel was closed.

Select a marker in **2D Viewport** or an item in **Entities** to inspect the same object. Use **Entities → Add Entity** to create a standalone entity or an instance of a prefab. Drag an editable marker to set local `Transform2D.x` and `Transform2D.y` overrides. Included entities are selectable but read-only; open their source scene to edit them.

To place a sprite without creating components by hand, drag a saved `.sprite.json` from **Project Files** onto a writable scene in the **2D Viewport** with the entity overlay visible. Each drop creates one entity with `Transform2D` and `Sprite` at the drop position. It respects **Snap** and is a single scene undo step. Leave the clip blank to use the first clip or choose an explicit clip in **Entities**.

A scene displays the `.map` with the same name in the same folder (for example, `levels/level.scene` and `levels/level.map`). The scene tab and standalone map tab share tile edits, dirty state, and undo/redo. **Layers** toggles individual layers and the scene’s entity overlay. Each tilemap needs a `.map.json` sidecar pointing to its `.tileset.json`; there is no project-wide atlas fallback.

To join map edges, open the `.map.json` sidecars in **Documents** and add [reciprocal connections](../docs/SDKConventions.md#connected-maps). The viewport edits one map at a time. **Build & Run** lets you play through the seam when your game calls `GameScene::cross_map`.

On a writable map, **Layers → Add Layer** creates an empty layer with **Order** `1` and selects it for painting. Select a tile layer and edit **Order**, then press **Enter** to apply. Edit a sprite's **layer** in **Entities → Sprite** or on its prefab. The editor and game draw larger numbers first: a canopy at `0` covers a player at `1`, with ground at `2`. At equal numbers, tiles draw before sprites, and each type keeps its usual order. New sprites default to `0`. Order edits are undoable; **Save All** writes them to the map or scene.

Turn **Paint** on in **2D Viewport**. Choose a tile or **Eraser** in **Tilesets**, then click a layer's name in **Layers** to set the target. Its checkbox only controls visibility. The viewport explains why painting is blocked if a selection is missing or the target is hidden. Hover **Paint** when ready to see the active brush and target. Painting updates the map in memory; selecting a brush or target does not edit the map. Without the editor, use the SDK's `Map::set_tile` and `write_map` to change the same native map.

The **Tilesets** palette shows the atlas as laid out in its PNG. Click a tile, or drag a rectangle to make a multi-tile stamp such as a whole house or tree. Use the zoom slider or Ctrl+wheel to resize it; hovering a tile shows its ID, flags and terrain tags. In the viewport, a translucent preview shows exactly what the next click paints, and the toolbar shows the current brush. Right-click a map cell to pick its tile as the brush (from the target layer, or the topmost visible tile if that is empty), or right-drag to copy a stamp from the map.

Choose a tool beside the brush selector: **Pencil** (B) paints dabs, repeating a stamp on a grid from the stroke's first cell so dragged stamps never overlap; **Rect** (R) drags out an area and fills it with the brush; **Fill** (G) fills the connected area of matching tiles (same ID and flip) on the target layer. E selects the Eraser. Rect and Fill also work with Solid/Walkable/Inherit and terrain brushes, and each is one undo step.

Press and drag to paint a continuous grid line, including fast pointer moves. Tiles, Eraser, solidity, and terrain brushes all use one undo command per press–drag–release stroke; a click is a one-cell stroke. Undo restores every changed cell, including terrain neighbors, and Redo restores the whole stroke. The shared map history retains 20 commands alongside layer/order edits. Leaving the canvas or map pauses painting and breaks interpolation; reentry paints the entered cell without connecting through unrelated views. Release, focus loss, pan/zoom/framing, brush/layer changes, save/reload, and switching views finish the stroke. Only changed cells are retained, not a whole-map snapshot each frame.

In Paint mode, switch the brush from **Tiles** to **Solid**, **Walkable**, or **Inherit**. Click or drag cells to force them solid, force them walkable, or clear the override and use the tileset flags from all layers. These brushes do not need a layer or an art tile, and do not change what is drawn. The amber overlay updates immediately; hover a cell to see its override. Undo and redo work in both map views. Saving solidity-only edits updates `.map.json` without rewriting the `.map` binary.

The viewport, Tilesets palette, and PNG viewer all use `PreviewImage` for PNG decoding and nearest-neighbor texture upload. Map and tileset previews can also apply an RGB color key. Tile slicing and transforms stay separate from image loading, so sprite previews can reuse it without adopting map rules.

### Create a tileset and tilemap

1. Open **Tilesets → +** and choose a PNG. Set the square cell size in pixels; both PNG dimensions must divide evenly into that size. Existing tilesets without `tile_size` default to 8 px. There can be up to 255 usable cells (the last cell of a legacy 256-cell atlas is not addressable).
2. Use **2D Viewport → + → New Tilemap**. Choose the map path, width and height in cells, and a tileset. This creates a native `.map` with an empty **Ground** layer and a `.map.json` sidecar that references the tileset. To put the map behind a scene, use the scene’s folder and basename.
3. In **Tilesets**, click a tile to edit its flags and, if this is the active map’s tileset, select it as the brush (drag across tiles for a multi-tile stamp). Flags such as `solid`, `ladder`, and `water` are saved in the `.tileset.json`, not copied into maps. Gameplay code decides how to use them; importing a tileset does not change existing game collision logic.
   Use **Settings → Tileset Properties** to define or delete flags for the entire tileset. Deleting a definition asks for confirmation and reports how many tiles will lose it. Use the selected tile’s checkboxes to assign or unassign flags without removing the definitions. Unchecked flags are omitted from the tile’s JSON. Changes reach the file on Save. **Settings** also contains the optional Transparent RGB color key.
4. To animate a tile, select its base tile and enter a name under **Tile Animation → Add Animation**. Add or reorder frames, setting each frame's one-based **Frame tile ID** and **Duration (ms)**. The animation preview loops immediately; the map viewport picks it up after saving the tileset. Keep painting the base tile ID: frames change only the image and never the tile's collision or other properties.

**Project Files** opens the PNG in **Images**, the `.tileset.json` in **Tilesets**, and the `.map` in **2D Viewport**. Keep the PNG, descriptor, map, and sidecar together when sharing a project.

### Author terrain transitions

1. Open the map's `.tileset.json` in **Tilesets**. In its right-hand properties column, scroll to **Terrain / Wang Sets**. Enter a name and choose **Create Set**. The set picker selects existing sets; the name field plus **Rename Set** renames the selected set. **Delete Set** confirms before removing its metadata and does not change map art.
   If the bottom dock is too short, use the main dock's **+ → Tilesets** to move authoring into the taller workspace. Terrain fields fit the property pane; button rows wrap when needed.
2. Choose **Tags → Corner**, **Edge**, or **Mixed (edges + corners)**. Corner sets describe shared vertices; Edge sets describe shared edges (useful for roads); Mixed sets describe both. Changing kind clears inactive tags. Add named colors with **Add Terrain Color**, then edit **Terrain name**, **Terrain color**, and the optional one-based **Representative tile**. Removing a color clears its tags and renumbers later color IDs consistently.
3. Choose **Tag color**, then tag tiles straight on the atlas: with **Tag terrain** checked (it turns on when you create a set), click or drag over a tile's corners (Corner sets: quadrants), edges (Edge sets: triangles) or both (Mixed sets: a 3×3 grid) to paint that color; right-click clears to **0: No terrain**. As in Tiled, every tagged tile shows a light fill with an outline in each terrain's color, merged where neighboring corners/edges share a color, so the art stays visible and untagged tiles stand out. Define tags according to the tile's own artwork. The **Selected tile** section below still offers the enlarged circle editor, **Fill Active Tags** and **Unassign Tile** for one tile at a time.
   **Coverage** counts the exact tag combinations painting can ask for and draws each missing one as a swatch; hover for its description and click it to give the selected tile those tags. Check **Count edges against unpainted cells** when terrain will be painted onto blank cells (always on for a single color). Mixed sets count all eight corners and edges: painting can ask for a corner that differs from both neighboring edges, so a 47-tile "blob" layout covers only part of what painting can request. Sets with more than 6561 combinations show only the tagged-tile count.
   **Detect from art** tags a block at once. Give each terrain a **Representative tile** (select a solid tile of that terrain and choose **Use Selected Tile**), then turn **Tag terrain** off, drag across the transition block on the atlas, and choose **Detect Tags From Art**. Each corner (its outer third of the tile) and edge (the middle third of that side) takes the terrain whose representative tile has the closest average color; mostly transparent areas become no terrain. It replaces the selected tiles' tags in this set; check the result on the atlas, then fix odd tiles by hand or choose **Undo Detection**, which restores the tags from before that detection.
4. **Paint Map With This Terrain** selects the set and color for the active map without modifying it. Tag edits apply to that brush at once, so you can tag, paint, and tag again without saving first; save the tileset to keep them. Alternatively, after saving the tileset, use **2D Viewport → Paint: on → brush selector → set name → color**. Choose **No terrain (transition eraser)** to clear terrain while maintaining transitions; the regular **Tilesets → Eraser** simply clears art without terrain matching. Selecting a regular tile or Eraser leaves terrain/solidity mode.
5. Select a visible target in **Layers**, then click or drag in the viewport. A terrain dab sets all active tags of its target and updates matching shared tags in the surrounding 3×3 area, preserving other tags. It retains an existing matching art variant; otherwise it chooses the lowest assigned tile ID. Tile 0 has no art and an all-zero signature. Each dab is atomic: a missing transition pattern leaves all nine cells untouched, ends the stroke, and reports the missing cell and the tags it needs in words (for example "top-left Grass, top-right Dirt, ..."). Earlier successful dabs in the stroke remain undoable together. Nonempty unassigned tiles and transformed affected tiles are refused rather than silently replacing or misreading their artwork; assign base tiles or clear their transforms first.
6. **File → Save Tileset** / **Save All** persists sets, colors, and tile signatures in the descriptor; save the map to persist painted native tile IDs/transforms. Close and reopen to resume authoring. Draft metadata and brush selection do not dirty the map until painting. Saved metadata refreshes the selected brush by set/color name; if either was removed or renamed, select it again. PNG pixels are unchanged. Use only artwork you own or have permission to distribute; reference screenshots are not asset sources.

The native `.tileset.json` adds a backwards-compatible `terrains` array. For example, a single fully tagged corner tile (not a complete transition atlas):

```json
"terrains": [{
  "name": "Ground",
  "kind": "corner",
  "colors": [{"name": "Dirt", "color": "#aa6633", "cell": 1}],
  "tiles": [{"cell": 1, "colors": [0, 1, 0, 1, 0, 1, 0, 1]}]
}]
```

Tile IDs are 1–255, color IDs are 1-based, and 0 means no terrain. Colors use `#RRGGBB`; a color's representative `cell` may be 0. The eight tags use Tiled Wang order: **top edge, top-right corner, right edge, bottom-right corner, bottom edge, bottom-left corner, left edge, top-left corner**. Corner sets require even slots zero; Edge sets require odd slots zero; Mixed uses all eight. The allocation-free SDK helper `sdk::plan_terrain_paint` in `libs/world/terrain_tiles.hpp` proposes at most nine changes without mutating the map; editor stroke history records original changed cells once and applies only successful proposals. Existing maps, tileset flags, animations, layers, and sidecar solidity keep their previous formats.

Drag empty viewport space to pan when painting is off. Middle-drag or hold **Shift** and left-drag to pan in either mode. Scroll to zoom around the cursor. **Frame** (**F** by default) centers the selected entity without changing zoom, and **Fit Screen** fits the game-size guide. Rebind framing and the drag modifier in **Shortcuts** for the current session.

**View** contains **Grid**, **Grid px**, **Snap**, and the game-size guide settings. Grid spacing and snap are measured in world pixels. In Paint mode the grid follows the tileset cell size.

In a scene or map tab, choose **View → Show Tile Property** to inspect a property from the map’s saved tileset. Amber highlights mark cells where at least one layer's base tile has the property, including layers hidden in the editor. **solid** is always available and reflects any cell override before considering the layers. Paint and undo update the overlay immediately; save tileset changes to update property assignments. Select **Off** to clear the overlay outside solidity painting. This view setting does not change project files, layer visibility, or gameplay.

**View → Validate Route** traces a single lane from named `spawn` to `goal` in a scene with a saved `path` tile property. Markers must be centered on endpoint cells. Cyan arrows show travel direction; errors show the first offending cell when available. The check includes hidden layers and unsaved scene/map edits without writing files.

**Game Size** sets the guide width and height in game pixels for this open scene tab. It defaults to **320 × 240** (the standard hires size); use **160 × 120** for lores or enter the size requested by the game’s `set_screen_mode` call. The guide is anchored at `(0, 0)` and does not resize the running game or change its emulated panel.

Use **Prefabs → Add Prefab** to create a reusable setup. Entities and Prefabs share the component editor: add or remove a local component, set a field, or reset an override. A component inherited from a prefab can only be removed at the prefab; removing a local copy restores the inherited values. Fields not set by the entity or prefab use their C++ component defaults. Exported defaults and named enum choices are optional registry metadata; older registries still work.

**BoxCollider2D** describes an axis-aligned rectangle in world pixels: `width` and `height` give the size, and `offset_x` and `offset_y` locate its top-left relative to the entity’s `Transform2D`. The selected entity shows an orange outline when the box has positive dimensions. The component can be inherited from a prefab or overridden on an entity. It describes a shape only: the scene-game starter supplies built-in component pools, but your game decides how to respond to a collision.

To label collision categories, add an indexed `collision_categories` array to `blit-project.json`, for example `["Default", "Door", "Enemy", "Pickup"]`, and reopen the project. In **BoxCollider2D → category**, pick a label or edit its numeric index. Changing the order of labels changes what those numbers mean. Render layers are separate. The game supplies a query mask; authoring a category alone does not make an object solid or trigger any behavior.

**Camera2D** is a view the game can select explicitly. Select a placed camera in **Entities** to see its frame in the viewport. Its `Transform2D` is the center of a fixed view; set `follow` to an entity reference such as `@player` to use that entity’s position instead. `clamp_to_map` defaults to true. Selecting or editing a camera does not change editor pan or zoom, or automatically activate it during gameplay.

**Sprite** displays the first frame of the selected clip on an entity with a `Transform2D`, using its `offset_x` and `offset_y` for the top-left corner in world pixels. Set `asset` to the project-relative descriptor path without `.sprite.json` (up to 63 UTF-8 bytes), and set `clip` to its name or leave it blank for the first clip. Previews inherit from prefabs and are independent of collider outlines. If the asset or clip cannot be resolved, the viewport keeps the entity marker. Reload the scene to refresh previews after editing a sprite file.

Use **File → Save** (**Ctrl+S**) on the active asset and **Edit → Undo / Redo** (**Ctrl+Z / Ctrl+Shift+Z**) for scene and map edits. **File → Revert** names the active dirty file and asks before discarding that file’s unsaved edits. Reverting a map also resets its other open view; it does not revert scene objects. **File → Save All** (**Ctrl+Shift+S**) writes changes across all workspaces, including inactive tabs. Play saves nothing. A scene tab shows a dot if its scene or map is dirty. Select a locally authored entity to **Duplicate** or **Delete** it; deletion is refused if another object references it.

Saving writes the root `.scene` in canonical format (formatting and comments are not retained). You can make the same changes by hand without opening the editor. Use **Reload** to pick up external edits when the file is clean. Closing an unsaved tab asks before discarding.

**Live** is a separate panel for inspecting a running World. Live edits are temporary and do not write scene files. A fresh Play loads the saved scene and applies entity overrides over prefab values and C++ defaults.

Scene authoring uses the manifest's `registry` path, or the configured build directory's `registry.json` if no path is specified. New native projects explicitly use root `registry.json`, so built-ins work before a first build. When adding a reflected custom component, build your project's registry exporter, copy `<build-dir>/registry.json` over the project's root `registry.json`, then reopen the project. Use **Build & Run** for scenes with that component; the generic preview cannot load game-specific types. For Platformer, build `platformer_registry` if its registry is missing.

The SDK scene and map codecs do not require SDL or a running World. A browser port can use the same codecs in WebAssembly with project files loaded into browser storage. Game launch and live inspection are separate from scene and map authoring.

## Author sprite animations

For a new sprite, choose the PNG from the list and accept the suggested **Sprite file** (or give it a project-relative name such as `assets/sprite/player`). The editor adds `.sprite.json` to extensionless names and avoids suggesting an existing filename. **Create draft** opens the new asset; **File → Save Sprite** writes it.

A new PNG starts as one full-image frame. If a project PNG already has a valid same-name `.sprite.json` pointing to it, a new draft reuses that descriptor’s frame dimensions. Set the grid explicitly for a new multi-frame sheet.

In **Sprites → Sheet settings**, choose rectangular frame dimensions from 1 to 2048 px. The grid must divide the sheet exactly. Pick cells, name clips, and use the frame list to reorder frames and edit their durations. **Set all** applies one duration to the clip; **Ctrl+Z** and **Ctrl+Shift+Z** undo and redo outside text fields.

**File → Save Sprite** writes frame order, durations, and loop settings, not PNG pixels. The browser exports the same descriptor. Platformer uses `Transform2D` and `Sprite` to render its actors from packed artwork. Gameplay still chooses movement, facing, and state-based animation. In a native project manifest, optional `scene_watch` paths let **Dev** reload game-authored dependencies such as sprite descriptors.


## Author a layered effect

In **VFX**, choose **New VFX…** (also in **File**) and enter a project-relative `.vfx.json` path in an existing folder. Open existing effects from **Project Files** or **File → Open File…**; either selects **VFX**. Set the effect's name and duration, then use **Add layer** to choose an existing sprite from **Sprites**. Pick a static atlas cell or a named clip, set the layer's pixel offset and timeline start, and use **Move back** or **Move front** to order overlapping art. A clip can also start at a nonzero time within its own animation.

To start from a PNG instead, choose **New layer from PNG…**. This opens the existing **Sprites** sheet picker. Choose a project PNG or, on Windows, use **Browse for PNG…** to import one. Set the frame grid, then select an atlas cell or author and select a named clip. **Save & bind cell** or **Save & bind clip** saves the sprite descriptor, adds that selection as a layer, and returns to the effect. Use **Save Effect** to persist the new layer.

To bind sounds, first save a cue file in **Audio**, then choose it under **Audio descriptor**, select **Add cue**, and set the cue ID and millisecond offset. **Play effect** runs the composed preview. Drag **Timeline (ms)** to inspect layers without firing sounds. **Stop effect** cancels playback and resets the preview to zero; any sound already playing can finish. Browser preview shows the art but does not audition WAVs. Use **Reload referenced assets** after changing a source sprite or audio descriptor.

Use **Show Text** to edit the same effect as JSON and **Show Preview** to return to the visual editor. **File → Save Effect** (**Ctrl+S**) saves the active effect; **Save All** also saves effects in inactive or hidden tabs. Closing an unsaved effect tab asks whether to save or discard it. Switching away from an effect preview stops its timeline playback.

For a smoke check, create the [Garden Walk effect from the SDK conventions](../docs/SDKConventions.md#authored-visual-effects). Open it from **Project Files**, scrub past 120 ms to see the overlapping fountain and gardener, then reorder the layers to confirm the change in paint order. On desktop, play from zero and listen for the immediate focus cue and delayed confirm cue. Save, close, and reopen the descriptor to confirm the layer order and cue bindings persist.


## Attach to an existing game

Start a Debug game with `blit dev` or pass `--bridge 127.0.0.1:8765`, then choose **File → Attach to Running Game…** and enter its local bridge address. The address field is only in the attach dialog; **Build & Run** and **Dev** connect automatically to a bridge-enabled Debug game. Prebuilt preview and packaged launches do not request a bridge.

Omit `--project` and pass `--connect 127.0.0.1:6132` to attach immediately. With `--project`, `--connect` only selects the address for a managed Debug game; opening a project does not launch it.

Select a named entity in **Live**, pick a component, edit a supported field, and click **Apply**. Use **Game** to pause, resume, refresh entities (**F5**), or disconnect. The command box is in **Tools → Console**. Live edits do not rewrite project files. The game window remains separate.
