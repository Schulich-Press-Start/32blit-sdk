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

1. Extract the **whole** editor kit. Start `Editor/32blit-editor.exe`, choose **File → New Project...**, choose **3D** or **2D**, enter a name and a writable parent folder, and click **Create**. The editor creates and opens a new child folder; it won't overwrite a project.
2. A 2D project starts with an empty scene. A 3D project starts with a floor, a camera and a light, so **Run** shows something at once. Both have `assets/`, `scenes/main.scene`, a built-in `registry.json`, and `blit-project.json` pointing to that scene. `game.cpp`, `CMakeLists.txt`, and `CMakePresets.json` are the source of a runnable game, not files you need to write to see your artwork. There are no Pong actors, rules, or required filenames for your sprites.
3. For a 2D game, add a `Transform2D` and `Sprite` to an entity, or create `scenes/main.map` and paint layers (see below). **File → Save All**, then **Preview**. The kit's prebuilt player reads the project's saved data, animates sprites, and draws the map. An empty scene is a blank game window. After saving another edit, use **Restart Preview** to see it in the running preview.

**File → 3D Game** changes between 2D and 3D later. The choice is saved as `scene3d` in `blit-project.json`, and the next **Run** configures it; you never delete the build folder. The editor offers to turn 3D on when a scene of a 2D project gets its first 3D component, and asks again before **Run** builds a game that cannot load the project's 3D scenes. The item is greyed out when the project's own `CMakeLists.txt` decides.

**File → Startup Scene** lists the project's scenes and marks the one the game opens first; choose another to change it. You can also right-click a scene's tab and choose **Use as startup scene**. The choice is saved at once as `scene` in `blit-project.json`.

New Project copies `Editor/SceneStarter/{game.cpp,CMakeLists.txt,CMakePresets.json}` and `Editor/SceneStarter/Runtime/` (the generic `game.exe` and its DLLs). It does not copy a reference game. A developer build without `SceneStarter` uses the SDK's `templates/scene-game` for the three source files; without a prebuilt runtime it offers **Run**, not a compiler-free preview. To provide **Preview** in that editor, place the complete kit `SceneStarter` next to its executable before creating a project.

## Playtest and build

Open a trusted project with **File → Open Project...** on Windows, or pass `--project <folder>` to the desktop editor. Choose the folder containing `blit-project.json`. Save or discard changes, stop the game, and disconnect Live before switching projects.

| Top-bar action | What runs |
| --- | --- |
| **Preview** | The generic player at the platform's `preview_exe`, with the project as its working directory and the selected saved scene passed through `--launch_path`. It supports native built-in 2D/3D components, not game-specific C++. The preview build exposes local Pause/Step controls. |
| **Restart Preview** | Stops the editor-managed generic player and launches the same saved selection again. It saves your changes first; Undo still works afterwards. |
| **Run** | CMake configures the project's platform preset and builds its `target` in Debug, then the editor runs the manifest's `exe` from the project folder. Steps with nothing to do are left out, so an unchanged game starts at once (see [Play, preview and build](../docs/site/src/editor/play-and-build.md#run)). Choose this for rules written in C++ **even when Preview is available**. A failed build does not fall back to the preview. |
| **Play** | For an existing project with `windows.play_exe`, runs that project's packaged game without rebuilding it. |
| **Live Run** | Configures the project if needed, then runs the SDK's own `blit dev` (`tools/blit-tools/blit_tools.py`) with build-on-save. It needs Python, but no installed `blit`. It watches the startup scene and its associated map for reload; optional `scene_watch` paths add dependencies. |
| **Stop** | Ends the editor-managed game or watcher. Close independent watchers before sharing a Live Run build folder. |

**Preview**, **Restart Preview**, **Run** and **Live Run** save every change first. If a file cannot be saved, nothing starts and a window names the file and the reason. For configuration, build, and game output, open **Tools → Build / Game Log**; a failed build or game opens it at the first error. **File → Reconfigure** configures without launching.

**Run** builds in Debug, so you can stop at a breakpoint in your own code and look at every variable. With Visual Studio, the SDK's drawing, physics and scene code is optimized even then, so a 3D game does not slow down while you work on it. Code you write yourself runs at Debug speed; measure it in a Release build: `cmake --build build-windows --config Release --target game`.

**File → Project Rendering → 3D Frame Mode** chooses how a 3D game makes its frames. It is saved as `frame_mode` in `blit-project.json`, and the next start uses it. **Off**, the default, draws each frame and then shows it. **Overlap** uses a second processor core and shows the exact picture one frame later. **Always** and **Adaptive** shift the last picture to follow the camera, which is smoother in a world that stands still, but can smear at edges. Keep **Off** until the game is too slow on the device you build it for.

**File → Project Rendering → Smooth distant textures (mipmaps)** stops fine textures from flickering far away and makes a 3D game a little slower. It is saved as `mipmaps`; the 3D views show it at once, and the game uses it the next time it starts.

The log follows running command output while scrolled to the bottom. Scroll up to read earlier output without jumping; scroll to the bottom to resume following.

Native SDL games configure stdout as unbuffered before `init()`, including Release builds, so `printf` and `blit::log` output appear in **Build / Game Log** while the game is running; no `fflush(stdout)` is needed. Rebuild an older executable with the updated SDK to get this behavior.

`blit::log("score %d", score)` writes one printf-style line on every target (desktop, Linux, and hardware) and adds the newline itself. Pass a level first, `blit::log(blit::LogLevel::Warning, "low health %d", hp)` or `LogLevel::Error`, to prefix the line `WARNING: ` or `ERROR: `; **Build / Game Log** shows those lines in yellow or red. A line keeps at most 254 characters, counting that prefix.


**Building outside the kit.** Install CMake and a desktop C++ toolchain ([Windows source build](../docs/SourceBuild.md)). The new project's `windows` preset uses the default CMake generator. The editor makes the kit's sibling `32blit-sdk` (or its development checkout) available to CMake unless you set `32BLIT_DIR` yourself. An extracted project's source contains no absolute SDK path. From its folder you can instead configure once with the SDK of your choice:

```powershell
cmake --preset windows "-D32BLIT_DIR=C:/path/to/32blit-sdk"
cmake --build build-windows --config Debug --target game
```

For MSYS2 GCC/Ninja, use the `windows-mingw` preset from a UCRT64 environment with the matching toolchain and SDL libraries. To use that toolchain in the editor, set `windows.preset` to `windows-mingw`, `windows.build_dir` to `build-mingw`, and `windows.exe` to `build-mingw/Debug/game.exe` in `blit-project.json`, then launch the editor from that environment and reopen the project. Use separate build folders for different generators. On Linux the starter uses the `linux` preset and `build-linux/game`.

**Packaging the editor.** A source build of the editor falls back to the checkout it was built from when there's no `32blit-sdk` beside it and `32BLIT_DIR` isn't set, so it stores that checkout's absolute path. For a kit you hand to others, configure the editor with `-DBLIT_EDITOR_EMBED_SOURCE_SDK=OFF`: the exe then contains no build-machine path and uses only the sibling `32blit-sdk` or `32BLIT_DIR`, including as the default SDK folder for **File > Import > Tiled Map**.

**Sharing a game.** Build the `game` target and distribute the executable **together with** its runtime libraries and its sibling `data/` directory, preserving that layout. The scene-game build stages authored data automatically; importing a sprite or map does not require editing a CMake asset list. No editor, checkout, or compiler is needed to play a distributed build. To share an *editable* project instead, include its manifest, source, registry, `scenes/`, `assets/`, and `Runtime/` if provided.

## Author a 3D scene

The desktop **Scene Viewport** opens each scene in its matching renderer. **File → New → 2D Scene…** creates a 2D scene; **3D Scene…** seeds a 3D camera and opens the 3D renderer. This is an authoring choice, not a runtime mode switch. Use separate scenes for distinct 2D and 3D areas; mix content only when both belong to the same active world. The current editor renders one path at a time and does not composite 2D and 3D. **View → Right panel** and **View → Bottom panel** show or hide generic workspace docks. Each dock can hold any panel; both docks start open.

**File → Project Rendering → 3D Resolution** chooses **Build default**, 160x120, 320x240, 480x272 or 640x480 for the game and **Preview**. Save All and stop the game first. The choice is saved as `render3d` in `blit-project.json`; the next **Run** reconfigures at that size, and **Preview** launches the matching generic player listed under the platform's `preview_profiles` (for example `Runtime/profiles/640x480/game.exe`). Both open a window whose emulated panel matches the chosen size. **Sharp text and HUD (2x)** in the same menu saves `output_scale` and doubles the game's screen and panel around the same 3D picture. The desktop editor's 3D viewports and mesh previews render at that size too (**Build default** renders at 160x120).

**View → Viewport resolution** overrides the 3D viewport size for the current editor session: **Auto** follows the project's 3D Resolution; 160x120, 320x240, 480x272 or 640x480 apply at once to every open 3D view, which then prepares its scene again. The game-frame guide and screen UI overlay show the size being rendered. Start the editor with `--viewport-res 640x480` (or `--viewport-res auto`) to choose it at launch. The setting is not saved; the game's own resolution is unaffected.

The same **Project Rendering** menu saves **Render target (FPS)** (1–240, default 60) and opt-in **Motion interpolation** (default off) as root `render_fps` and `motion_interpolation` fields. These controls also work in the browser editor's exported project. Restart **Play**, **Live Run**, or **Preview** to apply saved changes; they do not reconfigure a running player or the authoring viewport. The simulation remains at 100 Hz, and a target is not a guarantee of device rendering speed.

**MeshRenderer3D → Advanced / all fields** exposes **lighting** (Unlit / Flat / Gouraud), **texture_mapping** (Perspective / Affine), **filter** (Nearest / PixelArt), and **double_sided**. Defaults remain Gouraud, Perspective, Nearest, and double-sided. PixelArt smooths footprint-sized bands at texture boundaries rather than blurring entire texels. Native component edits apply immediately for both entities and prefabs, and the viewport redraws with them; the same component section contains every reflected field, provenance, explicit overrides and resets. `Sprite3D.clip_bottom` is available there too. Custom uint32-backed enum fields retain registry-provided named choices.

Use **File → Import → Model…** (or **Import Model…** in **Meshes**) for static Wavefront OBJ/MTL, glTF 2.0 (`.gltf`/`.glb`) or FBX models; the dialog detects the format from the extension. Import bakes node transforms, triangulates polygons, strips and fans, keeps normals (flat normals are generated where missing) and the first UV set, and copies opaque PNG/JPEG diffuse textures, whether files beside the model, glTF data URIs and GLB buffers, or FBX embedded images. Diffuse/base colours become materials. Vertex colours (glTF `COLOR_0`, FBX colour sets, OBJ `v x y z r g b`) are kept: when every face has one colour, faces are grouped into one submesh per colour at no runtime cost; real gradients are stored per vertex. Skins, morph targets and animations are skipped with one note each. Open a `.mesh.json` in **Meshes**, then drop it into a 3D scene or use **Scene tools… → Add mesh at view target**. Both place at the authoring view target, not a cursor raycast. Materials open with RGB/texture controls; source JSON remains available. Saved references prevent deleting required mesh/material/texture files. Reimport verifies ownership and refuses external output edits; see [SDK 3D conventions](../docs/SDKConventions.md#saved-3d-project-data).

Click geometry or select an entity in **Entities**. **Frame Selection** or `F` frames it. Right-drag/Alt-left orbits, middle/Shift-drag pans, and the wheel dollies. The upper-right XYZ gizmo controls only the authoring camera: drag to orbit or click an axis. Enable the transform gizmo in **View options…** and choose **Move**, **Rotate**, or **Scale** in the toolbar. Move uses world XYZ arrows; Rotate and Scale use local axes. Completed drags are one Undo step, Escape cancels, and Shift snaps. Inspector values remain local position, normalized XYZW rotation and positive XYZ scale. Gizmos author only changed channels, preserving unrelated inherited values.

Add `Parent3D` and use **parent** (the entity picker described under the inspector) to choose a key, or **None** to clear it. **Select parent** navigates without reparenting. Transform values say **Local to parent** or **World (no parent)**. Raw `parent=@entity_key` repair remains available. Moving a parent moves its descendants; child gizmos write local values through the parent basis. The original [Physics Workshop](../examples/three-d-physics-workshop/README.md) demonstrates parented geometry and physics; invalid scale, cyclic references and unsupported parenting are rejected rather than approximated.

For ground-projected model shadows, enable **cast_shadows** on each `MeshRenderer3D` caster and on the directional `Light3D`; set the light's **shadow_plane_y** and **shadow_opacity**. Aim the light downward. Shadows default off, project only onto a horizontal plane and retain foreground depth occlusion; point lights and sprites do not cast them.

Add `Sprite3D` alongside `Transform3D` to place an animated PNG in the world. `asset` is the existing `.sprite.json` descriptor stem (for example `assets/sprite/lantern`); `clip` names a saved clip. `billboard` selects Fixed (`0`), Axial Y (`1`), or Camera (`2`). Width/height use world units; pivot Y `0` anchors the feet. `flip_x` mirrors the selected atlas frame. Rectangular cells and NPOT sheets keep their original pixels; transparent padding and holes do not become opaque black. Cutout (`blend=0`) shares depth with meshes; Alpha (`blend=1`) is sorted back-to-front with mesh depth testing and no depth writes. Intersecting translucent quads retain object-sorted transparency limitations. A sprite is visual only: add a separate `Collider3D` and `RigidBody3D` when collision is needed. **Sampling** chooses **Nearest** (`filter=0`) or **Pixel-art footprint** (`filter=1`). Nearest is crisp only at a whole number of screen pixels per sprite pixel; the footprint filter keeps small details in proportion at any size but softens edges. For crisp characters in perspective, game code sizes and snaps their cards to whole pixels and keeps Nearest (see [SDK conventions](../docs/SDKConventions.md)).

`Ui3D` references an existing `.ui.json` layout, with pixel resolution taken from the layout and world size/pivot/facing authored on the component. In a running game, `GameScene3D::pointer` maps logical framebuffer input onto the depth-tested panel and returns a `Ui3DAction`; game code owns the action IDs. Press and release on the same unobscured button activates it; leaving or losing pointer focus cancels. Keyboard/controller navigation uses `Scene3D::navigate_ui`. The authoring viewport still selects and edits objects; **Preview** launches the selected **saved** scene in the external generic player rather than playing unsaved authoring state. A screen-space `UiScreen` HUD is drawn after the 3D scene to remain on top.

To block out a level without modelling anything, choose a cube, sphere, plane, cylinder or capsule under **Scene tools → Add shape...** (also in **Entities → Add entity...**). The shape stands on the ground in the middle of the view. It is 1 m high, except the flat plane, and **Add a Collider3D** in the same list decides whether characters and physics objects stop at it. Change its colour with **Color** in `MeshRenderer3D`, or give it a `texture` or `material` there. The first use of a shape writes its mesh to `assets/shapes/`; later ones share that file. Scale spheres, cylinders and capsules by the same amount on every axis, because their colliders cannot be stretched.

For full-screen menus over the world, choose a layout under **Scene tools → Add full-screen UI...**. This adds an entity with a `ScreenUi` component: visible, and dimming and pausing the game while it is open. Uncheck `visible` to open it from code, or set `menu_toggles` to open it with MENU. With **Screen UI** checked in the viewport toolbar, visible layouts, and the selected one even when hidden, appear inside the game-frame guide exactly as the game draws them. **Preview** and **Run** show them too; see [Scene-authored menus](../docs/SDKConventions.md#scene-authored-menus-screenui) for the game-side API.

The original [Sprite Lantern Workshop](../examples/three-d-sprite-workshop/) contains two transparent 90 × 40 PNG atlases with 30 × 20 cells, named `idle`/`wave` clips, opaque-black artwork, all three facing modes, a moving parent, mesh occluders, a separate courier collider, an interactive world panel, a screen HUD and a full-screen pause menu (`pause_menu`, a `ScreenUi`). **Run** adds A/clip, B/flip, Y/facing and D-pad/X panel controls; MENU opens the pause menu, which dims and pauses the world and acts on Resume, Clip, Flip, Facing and Reset. Compiler-free **Preview** loads the saved components and opens the same pause menu with MENU, printing button IDs, but does not run that game's custom action handlers or HUD. Its `scenes/closeup.scene` provides a second saved selection with near-plane-crossing sprite geometry. The manifest keeps the actual generic player at `Runtime/player/game.exe` separate from the custom game installed to `Runtime/bin/game.exe`; neither path represents a supplied binary until its real build is installed.

The metre grid is an authoring overlay, not depth-tested game geometry. **Add camera from view (make active)** creates a saved camera and deactivates the prior editable active camera in one Undo transaction. **Align this saved camera to view** stages only the selected camera's transform. Navigation never changes saved cameras. **Game → Pause**, **Step 10 ms**, and **Resume** control the external player; stopping it does not copy runtime state into authoring documents.

Native editor presentation is nonblocking and paced; unchanged 3D resources/images stay cached. `BLIT_EDITOR_PROFILE=1` logs UI/raster/upload/draw/presentation timing. Browser 2D authoring remains available, but native 3D rendering/gizmos/import and external Play are not advertised as browser operations.

Scene authoring keeps the 256-object/16-source caps, but derives component/field capacity from the loaded registry instead of imposing the smaller 2D parser budget on 3D scenes. This includes custom-component fields. Undo/redo snapshots store used records only and restore the full editing capacity.

The original [3D Workshop test project](../examples/three-d-workshop/README.md) exercises this workflow without compiling project-specific C++.

## Arrange the editor

**Project Files** shows relevant files in a collapsible tree rooted at the project. Open a `.scene` or `.map` in **Scene Viewport**, a `.tileset.json` in **Tilesets**, a PNG in **Images**, or a `.font` in **Fonts**. The read-only **Images** and **Fonts** panels start closed. **Images** provides Fit, 1:1, and zoom controls; its scrollbars pan enlarged images. Paths shown in the editor are project-relative and use `/`. **File → Open File…** uses the same routing. Hidden directories, common build folders, and unsupported extensions are skipped. Other assets are listed without a preview.
  Right-click files or folders to **Copy**, **Paste** into a folder or the project root, or **Delete**. Paste never replaces an existing path. Copying a native `.map` also copies its `.map.json` and `.map.props` companions when present, preserving typed metadata/file payload references and collision properties. All native-map destinations are checked before copying any family member. Deletion is permanent and requires confirmation; close affected assets before deleting them.
  Open `assets/input.bindings` to edit a game's keyboard and gamepad bindings in **Input**. Save, then relaunch the game to apply changes.

New assets use the conventional folders: sprite descriptors in `assets/sprite/`, tilesets in `assets/tileset/`, UI layouts in `assets/ui/`, audio cue descriptors and WAV sources in `assets/audio/`, effects in `assets/vfx/`, and imported fonts in `assets/font/`. New folders are created as needed; you can choose a different existing project folder. Existing project-relative asset references are not moved.

**Documents** is for text files without a dedicated workspace. Text tabs are editable and show line numbers, the active line, and the caret’s line and column. Press **Ctrl+S** or choose **File → Save Document**. Unsaved text is marked on the tab and included in **Save All**. If a file changed on disk after opening, save refuses to overwrite it. Opening a document or scene tab does not change the startup scene for Play.

A project opens with three panels: **Scene Viewport** in the main dock, **Entities** in the right dock and **Project Files** in the bottom dock. Open any other panel with a dock's **+**. Use **+** in **UI**, **Audio**, **VFX**, or **Input** to create a new asset without opening Project Files. Opening a `.sprite.json`, `.ui.json`, `.audio.json`, `.vfx.json`, or `.bindings` file selects its dedicated tab. The editor reopens the Main tab that was active when the project was last closed.

**Input** edits a `.bindings` file one action per row, under the column headers **Action**, **Fallback button**, **Keyboard** and **Gamepad**. Rows list the actions the game declares in code with `SDK_INPUT_ACTIONS` (read from `registry.json`), followed by the actions the file names. **+ Add action** asks for a name (letters, digits, `_`, `-` and `.`, not already used) and a fallback button, and adds an `action fallback BUTTON` row; the **...** button beside an action renames it or deletes its rows. **Fallback button** is a dropdown of the 32blit button names and `none`, followed by **file** when this file sets it or **code** when it comes from the game's code; for an action declared in code, **Code fallback** removes the file's row again. Each key or controller binding has a dropdown of the names the game accepts, **Press** to replace it with the next key or controller button you press, and **x** to remove it; **+ Key** and **+ Button** at the bottom of the **Keyboard** and **Gamepad** cells add one the same way. **Esc** cancels a capture. The lower pane lists problems: names and fallback buttons the game cannot load, a second fallback row for one action, and lines that are not rows are errors; repeated rows, a key or button shared by two actions, and, once the game declares actions in code, actions neither the code nor a fallback row declares are warnings; a file fallback that replaces a different code fallback is a note. Comments and lines the panel does not edit are kept as written. **Show Text** switches to the raw file. Undo, Redo, Save, and the unsaved marker work as in the other asset tabs.

Each dock's **+** opens or moves a panel into that dock, even if it is empty. Drag a tab within a dock to reorder it or onto another dock to move it. Dropping outside the docks leaves it in place. Drag the dividers to resize the docks. Each project saves its dock layout and open tabs in `.editor-layout.json` at the project root, and reopening the project restores them. New projects list that file in `.gitignore`. Delete it to return a project to the default panels.

## Author a UI layout

In **UI**, use **+** or **File → New → UI layout…** to create a layout, then use **Add Widget** for a panel, label, or button. Left-drag a widget to move it, scroll to zoom at the cursor, middle-drag to pan, and click **Fit View** to reset the view. Select a widget on the canvas or in the picker to edit its exact bounds, text, and **Layer**. Lower layers draw in front; widgets on the same layer draw in the order they appear in the layout. A button can be disabled or marked **Initial focus**. **Show Text** opens the same asset as JSON; save and relaunch the game to see your changes.

Under **Style**, edit **Fill color**, **Border color**, and (for labels and buttons) **Text color**. Each has its own alpha (**A**): `0` is transparent and `255` is opaque. Use **Reset** to restore that color's default. A focused button keeps its focus outline so a transparent border doesn't hide controller focus.

Use **Font** to choose a packed `.font` file inside the project, or **Built-in (minimal_font)** to clear the selection. Labels and buttons preview the actual bitmap glyphs. **Fonts** imports update the picker automatically. On Windows, **Project Files** and the pickers list files added outside the editor by themselves. After replacing a font outside the editor, or adding one on another system, click **Refresh files** in **Project Files**. The editor reports missing or malformed fonts; a failed picker choice leaves the layout unchanged.

Enable **Wrap text** on a label or button to fit words to its inner width. The preview uses the same font and line breaks as the game. If the text still clips, increase the widget’s size; the inspector warns rather than resizing it automatically.

Try `assets/pause.ui.json` in Garden Walk. Open the pause menu with **Esc** or controller **Start**, move focus with the arrow keys or D-pad, and activate with **Enter** or controller **A**. The layout owns the button IDs and appearance; game code decides what each ID does.

## Preview and import bitmap fonts

Open a `.font` in **Project Files**, such as Garden Walk's `assets/font/garden.font`. The read-only **Fonts** panel shows the cell size, line spacing, an editable sample rendered in that font, and an ASCII 32–127 glyph grid. Hover a cell to see its character code and advance. Editing the sample does not change the font file.

1. Put a PNG sheet in the project. Arrange fixed-size frames left to right, then top to bottom, starting with **space** (32) and ending with **DEL** (127). Keep a cell for each code, even if blank. Use a transparent background: pixels with alpha 128 or greater become ink; RGB is ignored. The PNG limit is 2048 × 2048 pixels and 16 MiB.
2. Choose **File → Import → Font…** (or **Import Font…** in **Fonts**). Select the project **PNG sheet** and enter **Frame width / height** (1–255 pixels). If the sheet has gutters between frames, enter **Sheet gap X / Y**. The frames and gaps must fit the sheet exactly without an outer margin. Cells beyond the first 96 are ignored.
3. Set **Glyph spacing** (extra pixels after each glyph; frame width plus spacing must be at most 255) and **Line spacing** (0–255 extra pixels after each line).
4. Review **Font file**, which defaults to `assets/font/<png-name>.font`, and click **Import**. This creates a new packed `.font` and previews it. It never overwrites an existing file and does not modify the PNG. Choose the generated file from the UI layout's **Font** picker and save the layout. No TrueType conversion tools are needed.

## Author audio cues

Use **Audio → +** to create `assets/audio/cues.audio.json` (or choose another project-relative `.audio.json` path). Put WAV sources in `assets/audio/`; the editor stores their project-relative paths in the cue descriptor. Select a cue or choose **New Cue**, then pick a project WAV. **Play Preview** auditions the selection in the desktop editor before you commit it. A change to an existing cue applies at once; a new cue needs **Add Cue**. Save with **Ctrl+S**, and relaunch the game. The game plays cues by ID, so changing a cue's WAV needs no C++ changes. Existing cue files and WAV references remain valid where they are.

Garden Walk plays sounds when pause-menu focus moves or an item is activated. Try **Save checkpoint** in the shed, then relaunch and choose **Restore checkpoint** to return to its authored arrival marker.

## Entities, components, and prefabs

- An **entity** is one object placed in a scene or spawned by game code. At runtime, the `World` identifies it by an entity handle. The scene key identifies the authored object; the name is what `world.find()` looks up. The editor uses the key as the name for new entities.
- A **component** holds data. Built-ins include `Name`, `Transform2D`, `Sprite`, `BoxCollider2D`, and `Camera2D`. Games can register their own types with `SDK_COMPONENT`. Adding a component makes its data available to game code; it does not attach behavior by itself.
- A **prefab** is an optional recipe for an entity's starting components and values. It has a key but no runtime handle. Each placement creates a separate entity. If you only need one instance, you can skip the prefab.

**Entities** and **Prefabs** have independent filtered navigation and property scrolling. A persistent **Authoring · Scene** header identifies the target and its saved state; **Reveal viewport** returns to it. Read-only includes and prefab instances carry row badges. The selected-object header keeps naming and object actions above the independently scrolling inspector. Component headers collapse consistently; **Expand components** and **Collapse components** apply to the selected inspector.

In **Entities**, **Sort: Scene order / Name** changes only the list presentation; with scene order active, drag an editable row and use the highlighted top/bottom insertion line, or use its context menu's **Move earlier / Move later** actions. Reordering is saved in scene-file order and participates in scene Undo/Redo. To place entities in nested, collapsible folders, right-click an entity and choose **Move to folder...** (type a path such as `World/Props` or pick an existing folder; **No folder** removes it), or drag an entity onto a folder row. Folders are organization metadata only (saved as the entity's `group`) and do not add game behavior.

For 3D scenes, reparent an entity by setting the `parent` field of its `Parent3D` component in the inspector. The editor keeps the entity's current world pose by recomputing its local `Transform3D` values, and rejects the edit without changing the scene if shear, reflection, a singular transform, a cycle, or a physics constraint makes that pose unrepresentable. This is different from a group folder: `Parent3D` changes inherited transforms in the game.

Native 3D component edits apply as soon as you finish them: numbers on Enter or when you leave the box, choices and checkboxes on click. Each applied edit writes only the changed fields and is one Undo step. An edit to an unfinished component, or to a scene that already fails to prepare, is kept so that it can be repaired. If a working scene rejects a value, the component keeps it with a local error until you change it again or press **Discard edits** (which discards that rejected draft, not authored overrides); Save, Save All, Undo and launch never silently drop such a draft.

Reflected numeric and text fields outside native 3D drafts are edited directly and commit once on Enter or when focus leaves the box. Named choices, booleans, asset pickers and entity pickers are immediate transactions. A field set on the entity has a bright name and a reset icon; inherited and default values have a dim name. The name's tooltip says which: **Set here**, **From the prefab key**, **Default value** or **Default value not known**. The **↺** reset icon (tooltip: **Remove this local override. Destination: …**, followed by the value the field returns to) removes only that field's local override. Editing an inherited value creates a local override only when its value changes. An explicit empty string is different from removing an override.

Every entity-reference field, such as `Camera2D.follow`, `Parent3D.parent` or `Joint3D.a`, on entities and prefabs uses the same picker: **None** writes `field=null`, and each placed entity in the scene writes `field=@key` (prefabs are not targets). Each choice is one Undo step. **Select target** (**Select parent** for `Parent3D`) selects the referenced entity without changing the field. A reference to an entity that is not placed in the scene shows as **(missing)**; choose another entity or **None** to fix it. Entity fields default to `null`.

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

Set **flip_x** on a Sprite to mirror its current frame horizontally without a second sheet or clip. **Scene Viewport** and the running game honor the same setting.

For a game-defined `Door` with string fields `scene` and `arrival`, choose the destination `.scene` and a named entity with `Transform2D` from that saved scene. Save destination edits before selecting a marker. The picker only writes data: **Run** is required to try the game's door behavior, and a `BoxCollider2D` alone does not switch scenes.

### Rename an entity or prefab key

In the native editor, select an entity and click **Rename...**, or use **Rename...** beside a prefab tree row (collapsed rows work too). The dialog shows the existing key and its defining source, including read-only includes, and starts with the current key. Enter a replacement and choose **Save All & Rename**. It saves all open editors before updating the definition and saved scene references throughout the project, including unopened scenes. An included prefab can be renamed directly without opening its source first. Invalid keys, same-namespace collisions, ambiguous include bindings, failed saves and external file changes are reported rather than truncated or overwritten. Cancel and an unchanged key do not save or create history.

Entity keys and prefab keys have separate namespaces. Renaming an entity also updates its default runtime/display Name; an explicitly customized Name is preserved. Typed entity references and prefab bases are updated, but literal string fields, C++ symbols/string lookups, assets and filenames are not. Update game-specific `world.find("old_name")` lookups yourself if they use the renamed default Name. Save and reopen, or **Preview**, to use the renamed saved data; a running player keeps its already loaded scene until restarted.

Use **Edit → Undo Project Rename** and **Redo Project Rename** for the project-wide saved operation. These are explicit history boundaries, separate from Ctrl+Z scene edits. Undo later edits in every affected scene, then **Save All** if a scene remains unsaved, before crossing a boundary. In particular, undoing edits that were already saved leaves the restored scene dirty until you save it again. The exact boundary's saved bytes must also be restored; subsequent formatting or external changes can still cause a conflict. Earlier scene undo/redo histories are parked, not erased, and restored when you undo the rename; redo restores the renamed branch and its history. Unrelated scene/map histories stay active. Open views retain selection and refresh their references/resources, and clean text tabs refresh too. Externally changed files or incompatible saved dependencies cause a conflict instead of losing subsequent work. Project rename history lasts for the current editor session.


## Author a scene without running the game

Open `.scene` and `.map` files from **Project Files**, use the viewport tab strip's **+**, or choose **File → New → 2D Scene / 3D Scene / Tilemap…**. A `.map` tab works without a scene or component registry. **Entities**, **Prefabs**, and **Layers** identify and follow the active scene/map, even when another asset workspace is visible. Reopen a closed panel with a dock's **+**; the plus tooltip distinguishes opening panels from creating assets.

Select a marker in **Scene Viewport** or an item in **Entities** to inspect the same object. Use **Entities → Add Entity** to create a standalone entity or an instance of a prefab. Drag an editable marker to set local `Transform2D.x` and `Transform2D.y` overrides. Included entities are selectable but read-only; open their source scene to edit them.

To place a sprite without creating components by hand, drag a saved `.sprite.json` from **Project Files** onto a writable scene in **Scene Viewport** with the entity overlay visible. Each drop creates one entity with `Transform2D` and `Sprite` at the drop position. It respects **Snap** and is a single scene undo step. Leave the clip blank to use the first clip or choose an explicit clip in **Entities**.

A scene normally uses the sibling `.map` (for example `levels/level.scene` and `levels/level.map`). An explicit native map marker takes precedence; otherwise an authored root may inherit exactly one distinct map from its included scenes. Ambiguous included maps are diagnosed. Scene and standalone map views share edits, dirty state and history. Legacy maps use a `.map.json` tileset association; richer native maps carry multiple native tileset bindings. There is no project-wide atlas fallback.

To join map edges, open the `.map.json` sidecars in **Documents** and add [reciprocal connections](../docs/SDKConventions.md#connected-maps). The viewport edits one map at a time. **Run** lets you play through the seam when your game calls `GameScene::cross_map`.

**+ Layer** in **Layers** asks for a layer name, creates an empty tile layer and selects it for painting. **Order** commits on Enter; lower numbers draw in front. Larger orders draw first, so a canopy at `0` covers a player at `1`, with ground at `2`. **Authored visible**, locking, opacity, projected offsets, parallax, tint and blend apply as soon as you change them: checkboxes and choices on click, numbers on Enter or when you leave the box. Each change is one map Undo step. Image/object/group layers remain in document order and expose retained source metadata. Their names are selectable, but painting requires an unlocked tile layer. **Visible in editor** is a view-only toggle, not the paint target or an authored visibility edit.

Turn **Paint** on in **Scene Viewport**. Choose a tile or **Eraser** in **Tilesets**, then click a layer's name in **Layers** to set the target. Its checkbox only controls visibility. The viewport explains why painting is blocked if a selection is missing or the target is hidden. Hover **Paint** when ready to see the active brush and target. Painting updates the map in memory; selecting a brush or target does not edit the map. Without the editor, use the SDK's `Map::set_tile` and `write_map` to change the same native map.

The **Tilesets** palette shows the atlas as laid out in its PNG. Click a tile, or drag a rectangle to make a multi-tile stamp such as a whole house or tree. Use the zoom slider or Ctrl+wheel to resize it; hovering a tile shows its ID, flags and terrain tags. In the viewport, a translucent preview shows exactly what the next click paints, and the toolbar shows the current brush. Right-click a map cell to pick its tile as the brush (from the target layer, or the topmost visible tile if that is empty), or right-drag to copy a stamp from the map.

Choose a tool beside the brush selector: **Pencil** (B) paints dabs, repeating a stamp on a grid from the stroke's first cell so dragged stamps never overlap; **Rect** (R) drags out an area and fills it with the brush; **Fill** (G) fills the connected area of matching tiles (same ID and flip) on the target layer. E selects the Eraser. Rect and Fill also work with Solid/Walkable/Inherit and terrain brushes, and each is one undo step.

Press and drag to paint a continuous grid line, including fast pointer moves. Tiles, Eraser, solidity, and terrain brushes all use one undo command per press–drag–release stroke; a click is a one-cell stroke. Undo restores every changed cell, including terrain neighbors, and Redo restores the whole stroke. The shared map history retains 20 commands alongside layer/order edits. Leaving the canvas or map pauses painting and breaks interpolation; reentry paints the entered cell without connecting through unrelated views. Release, focus loss, pan/zoom/framing, brush/layer changes, save/reload, and switching views finish the stroke. Only changed cells are retained, not a whole-map snapshot each frame.

In Paint mode, switch the brush from **Tiles** to **Solid**, **Walkable**, or **Inherit**. Click or drag cells to force them solid, force them walkable, or clear the override and use the tileset flags from all layers. These brushes do not need a layer or an art tile, and do not change what is drawn. The amber overlay updates immediately; hover a cell to see its override. Undo and redo work in both map views. Saving solidity-only edits updates `.map.json` without rewriting the `.map` binary.

The viewport, Tilesets palette, and PNG viewer all use `PreviewImage` for PNG decoding and nearest-neighbor texture upload. Map and tileset previews can also apply an RGB color key. Tile slicing and transforms stay separate from image loading, so sprite previews can reuse it without adopting map rules.

### Import Tiled assets one way

In the desktop editor, choose **File → Import → Tiled Map…**, enter a project-relative `.tmx` or `.tmj` source, the SDK folder and host Python executable, then **Convert and open native scene**. Copy external source dependencies into the project deliberately first. The editor invokes the same host converter as `blit import`, not a second parser. Conversion validates before publication, refuses unsafe paths and refuses replacing authored or externally modified outputs. The original Tiled files are not rewritten.

Text/SVG source artwork is baked to PNG only at import time using the optional host Tiled/Qt rasterizer. Ordinary imports do not need Qt. The dialog explains local font resolution and requires acknowledgement when text needs it; inspect the real converted scene and any transparency/font diagnostics. Font substitution cannot be verified automatically. Missing, failed or corrupt renderer output is an error; a genuinely transparent result may be legitimate. Original typed metadata is retained. The SDK and browser consume native bitmap assets, not a vector renderer.

Native preparation, projection, picking and software compositing are shared with playback: orthogonal, isometric, staggered, hexagonal and oblique maps; rectangular cells/art; multiple atlases and image collections; flips/rotations, animations, ordered nested tile/image/object/group layers and render attributes. Sparse negative chunks do not become a huge dense map. **Scene Viewport → View options… → Native tiles / image collections** selects any map tileset and native tile reference; known metadata-only cells are labeled **No pixels**, not given fake artwork. Complex tileset descriptors open with their complete validated native JSON in **Tilesets**. See [native tilemaps](../docs/NativeTilemaps.md) and the [Tiled compatibility matrix](../docs/TiledCompatibility.md) for precise limits and semantics.

Generated native maps can be intentionally painted and saved, but the viewport warns that reimport will then refuse to overwrite those edits. There is no Tiled export/roundtrip. For an independent native fork, use existing **Project Files → Copy / Paste** on the necessary native dependency bundle and update the copied references deliberately. Do not expect edits in that fork to update the Tiled source. Browser authoring opens the same converted files through **Import Project ZIP**; raw Tiled conversion remains host-only.

Map picking, brush footprints, terrain neighbors, entity movement and sprite feet follow shared projection geometry while collision coordinates remain logical pixels. Painting respects layer/group locks and projected offset/parallax. Pencil, rectangle, sampling, sparse solidity and Undo/Redo preserve native references and untouched metadata/transforms. Filling an unbounded empty region is refused with guidance to choose a rectangle. Cell-grid/property overlays report when a zoomed-out view exceeds their display budget; this never removes map data. Unchanged viewport composites and uploads are cached; animation invalidates on actual frame changes.

### Create a tileset and tilemap

1. Open **Tilesets → +** and choose a PNG. Set the square cell size; both dimensions must divide evenly into it. Existing descriptors without a size default to 8 px. Native references are 32-bit; 256-cell and larger atlases are addressable. This simple atlas-creation path is separate from the richer imported native tileset/image-collection representation.
2. Use **Scene Viewport → + → New Tilemap**. Choose the map path, width and height in cells, and a tileset. This creates a native `.map` with an empty **Ground** layer and a `.map.json` sidecar that references the tileset. To put the map behind a scene, use the scene’s folder and basename.
3. In **Tilesets**, click a tile to edit its flags and, if this is the active map’s tileset, select it as the brush (drag across tiles for a multi-tile stamp). Flags such as `solid`, `ladder`, and `water` are saved in the `.tileset.json`, not copied into maps. Gameplay code decides how to use them; importing a tileset does not change existing game collision logic.
   Use **Settings → Tileset Properties** to define or delete flags for the entire tileset. Deleting a definition asks for confirmation and reports how many tiles will lose it. Use the selected tile’s checkboxes to assign or unassign flags without removing the definitions. Unchecked flags are omitted from the tile’s JSON. Changes reach the file on Save. **Settings** also contains the optional Transparent RGB color key.
4. To animate a tile, select its base tile and choose **Tile Animation → Add Animation**. Add/reorder frames and set each one-based tile reference. **Duration (ms)** uses the same number box as other fields: drag to scrub, or click and type an exact positive integer, then press Enter. Invalid text remains unapplied and blocks saving until corrected or discarded; values are never silently clamped. Tile durations support the full uint32 range, including 70000 ms. **Edit → Undo / Redo** restores duration edits; unrelated structural animation edits establish a new duration-history boundary. The map uses saved animation changes, and tile properties still belong to the base reference.

**Project Files** opens the PNG in **Images**, the `.tileset.json` in **Tilesets**, and the `.map` in **Scene Viewport**. Keep the PNG, descriptor, map, and sidecar together when sharing a project.

### Author terrain transitions

1. Open the map's `.tileset.json` in **Tilesets**. In its right-hand properties column, scroll to **Terrain / Wang Sets**. Enter a name and choose **Create Set**. The set picker selects existing sets; the name field plus **Rename Set** renames the selected set. **Delete Set** confirms before removing its metadata and does not change map art.
   If the bottom dock is too short, use the main dock's **+ → Tilesets** to move authoring into the taller workspace. Terrain fields fit the property pane; button rows wrap when needed.
2. Choose **Tags → Corner**, **Edge**, or **Mixed (edges + corners)**. Corner sets describe shared vertices; Edge sets describe shared edges (useful for roads); Mixed sets describe both. Changing kind clears inactive tags. Add named colors with **Add Terrain Color**, then edit **Terrain name**, **Terrain color**, and the optional one-based **Representative tile**. Removing a color clears its tags and renumbers later color IDs consistently.
3. Choose **Tag color**, then tag tiles straight on the atlas: with **Tag terrain** checked (it turns on when you create a set), click or drag over a tile's corners (Corner sets: quadrants), edges (Edge sets: triangles) or both (Mixed sets: a 3×3 grid) to paint that color; right-click clears to **0: No terrain**. As in Tiled, every tagged tile shows a light fill with an outline in each terrain's color, merged where neighboring corners/edges share a color, so the art stays visible and untagged tiles stand out. Define tags according to the tile's own artwork. The **Selected tile** section below still offers the enlarged circle editor, **Fill Active Tags** and **Unassign Tile** for one tile at a time.
   **Coverage** counts the exact tag combinations painting can ask for and draws each missing one as a swatch; hover for its description and click it to give the selected tile those tags. Check **Count edges against unpainted cells** when terrain will be painted onto blank cells (always on for a single color). Mixed sets count all eight corners and edges: painting can ask for a corner that differs from both neighboring edges, so a 47-tile "blob" layout covers only part of what painting can request. Sets with more than 6561 combinations show only the tagged-tile count.
   **Detect from art** tags a block at once. Give each terrain a **Representative tile** (select a solid tile of that terrain and choose **Use Selected Tile**), then turn **Tag terrain** off, drag across the transition block on the atlas, and choose **Detect Tags From Art**. Each corner (its outer third of the tile) and edge (the middle third of that side) takes the terrain whose representative tile has the closest average color; mostly transparent areas become no terrain. It replaces the selected tiles' tags in this set; check the result on the atlas, then fix odd tiles by hand or choose **Undo Detection**, which restores the tags from before that detection.
4. **Paint Map With This Terrain** selects the set and color for the active map without modifying it. Tag edits apply to that brush at once, so you can tag, paint, and tag again without saving first; save the tileset to keep them. Alternatively, after saving the tileset, use **Scene Viewport → Paint: on → brush selector → set name → color**. Choose **No terrain (transition eraser)** to clear terrain while maintaining transitions; the regular **Tilesets → Eraser** simply clears art without terrain matching. Selecting a regular tile or Eraser leaves terrain/solidity mode.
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

Tile references are nonzero 32-bit values; terrain color IDs remain 1–255 and color `0` means no terrain. Colors use `#RRGGBB`; representative tile `0` means none. The eight logical tags keep Wang order: top edge, top-right, right edge, bottom-right, bottom edge, bottom-left, left edge, top-left. The SDK planner proposes at most nine changes without mutating the map; the editor applies a complete successful dab and records original cells once. Legacy BTMP v1/v2 maps remain readable; saving uses the richer native format, so rebuild older game runtimes before consuming newly saved maps.

Drag empty viewport space to pan when painting is off. Middle-drag or hold **Shift** and left-drag to pan in either mode. Scroll to zoom around the cursor. **Frame** (**F** by default) centers the selected entity without changing zoom, and **Fit Screen** fits the game-size guide. Rebind framing and the drag modifier in **Shortcuts** for the current session.

**View options…** contains grid, logical entity snap, the native tile palette and view-only guide settings. Paint grids use the map's cell dimensions and projection; entity snap remains in logical pixels.

In a scene or map tab, open the viewport's **View options...** popup and choose a property under **Show Tile Property** to inspect it from the map’s saved tileset. Amber highlights mark cells where at least one layer's base tile has the property, including layers hidden in the editor. **solid** is always available and reflects any cell override before considering the layers. Paint and undo update the overlay immediately; save tileset changes to update property assignments. Select **Off** to clear the overlay outside solidity painting. This view setting does not change project files, layer visibility, or gameplay.

**Validate Route** in the viewport's **View options...** popup traces a single lane from named `spawn` to `goal` in a scene with a saved `path` tile property. Markers must be centered on endpoint cells. Cyan arrows show travel direction; errors show the first offending cell when available. The check includes hidden layers and unsaved scene/map edits without writing files.

**Guide size (pixels)** changes only this open tab's view guide, initially **320 × 240**. Edit either value and press Enter or leave the box. It is not saved to game data and does not change player resolution. **File → Project Rendering** separately saves rendering settings for a subsequent player launch.

Use **Prefabs → Add Prefab** to create a reusable setup. Entities and Prefabs share the component editor: add or remove a local component, set a field, or reset an override. A component inherited from a prefab can only be removed at the prefab; removing a local copy restores the inherited values. Fields not set by the entity or prefab use their C++ component defaults. Exported defaults and named enum choices are optional registry metadata; older registries still work.

**BoxCollider2D** describes an axis-aligned rectangle in world pixels: `width` and `height` give the size, and `offset_x` and `offset_y` locate its top-left relative to the entity’s `Transform2D`. The selected entity shows an orange outline when the box has positive dimensions. The component can be inherited from a prefab or overridden on an entity. It describes a shape only: the scene-game starter supplies built-in component pools, but your game decides how to respond to a collision.

To name collision categories, choose **File → Collision Categories...**: add, rename, reorder or remove up to 32 names, then **Save** writes them to `collision_categories` in `blit-project.json` (other settings are kept) and the inspector uses them immediately. Colliders store category numbers, so reordering or removing names warns that existing colliders keep their numbers and show different names. In **BoxCollider2D → category**, pick a name. **BoxCollider2D → mask** shows one checkbox per category with **All** and **None**: a box detects the categories ticked in its mask (all by default). Render layers are separate. `OverlapTracker::update(entity)`, `sweep_entities(world, entity, delta)` and `GameScene::sweep(entity, delta)` use the entity's own mask; calls given a mask use that instead. Authoring a category or mask alone does not make an object solid or trigger any behavior.

**Camera2D** is a view the game can select explicitly. Select a placed camera in **Entities** to see its frame in the viewport. Its `Transform2D` is the center of a fixed view; choose an entity in the `follow` picker (saved as `follow=@player`) to use that entity’s position instead. `clamp_to_map` defaults to true. Selecting or editing a camera does not change editor pan or zoom, or automatically activate it during gameplay.

**Sprite** displays the first frame of the selected clip on an entity with a `Transform2D`, using its `offset_x` and `offset_y` for the top-left corner in world pixels. Set `asset` to the project-relative descriptor path without `.sprite.json` (up to 63 UTF-8 bytes), and set `clip` to its name or leave it blank for the first clip. Previews inherit from prefabs and are independent of collider outlines. If the asset or clip cannot be resolved, the viewport keeps the entity marker. Reload the scene to refresh previews after editing a sprite file.

**File → Save** (**Ctrl+S**), **File → Revert** and **Edit → Undo / Redo** (**Ctrl+Z**; **Ctrl+Y** or **Ctrl+Shift+Z** to redo) act on the panel you last worked in: the last of Scene Viewport, Entities, Prefabs, Layers, Sprites, Tilesets, Documents, UI, Audio, Input or VFX to take a click or keyboard focus. Browsing Project Files, Images, Fonts, Meshes, Live or Tools keeps that target. Each item names the kind and file it acts on, for example **Save Scene (main.scene)** or **Undo Map Edit (main.map)**, and the Save tooltip shows the project paths. In a viewport tab, Save writes the scene and its map, whichever have unsaved edits (**Save Scene and Map (…)** when both do); Undo, Redo and Revert act on the map while painting, in a `.map` tab or from Layers, and on the scene otherwise. With focus outside a text field, the first **Ctrl+Z** discards a pending inspector draft; a second press undoes the last applied transaction. Saving is not required for Undo. **File → Revert** asks before discarding the file; reverting a shared map also resets its other views, not scene objects. **Save All** includes inactive workspaces but refuses unresolved inspector, effect or duration drafts. Launch actions save nothing. A scene tab's dot covers its scene, map and pending inspector edits. **Duplicate entity…**, **Rename key…** and **Delete entity** act on the displayed selected key; references can prevent deletion.

Closing the editor or switching projects with unsaved files asks first. While files are unsaved, the desktop editor also keeps safety copies in the user's own folder (`%APPDATA%\32blit\Editor\safety-copies`), never in the project, and offers them after a crash. **File → Safety Copies** sets the interval or turns them off.

Saving writes the root `.scene` canonically (formatting/comments are not retained). External file changes are still protected. **Reload** reads a clean file. Closing a dirty viewport enumerates the scene/map resources actually at risk and offers **Save and Close**, **Discard and Close**, and **Cancel**; save conflicts leave it open with the diagnostic. Shared maps that remain open in another view are not misleadingly offered for discard.

**Live** is a separate panel for inspecting a running World. Live edits are temporary and do not write scene files. A fresh Play loads the saved scene and applies entity overrides over prefab values and C++ defaults.

Scene authoring uses the manifest's `registry` path, or the configured build directory's `registry.json` if no path is specified. New native projects explicitly use root `registry.json`, so built-ins work before a first build. When adding a reflected custom component, build your project's registry exporter, copy `<build-dir>/registry.json` over the project's root `registry.json`, then reopen the project. Use **Run** for scenes with that component; the generic preview cannot load game-specific types. For Platformer, build `platformer_registry` if its registry is missing.

The SDK scene and map codecs do not require SDL or a running World. A browser port can use the same codecs in WebAssembly with project files loaded into browser storage. Game launch and live inspection are separate from scene and map authoring.

## Author sprite animations

For a new sprite, choose the PNG from the list and accept the suggested **Name and path** (or edit its project-relative folder and name). The editor adds `.sprite.json` and chooses an unused name. **Create draft** opens the new asset; **File → Save Sprite** writes it.

New asset dialogs prefill a project-relative folder and name, with the name selected for quick replacement. Change the folder or name as needed; the file type adds its own extension. If a suggested name is already used, the editor chooses `-2`, `-3`, and so on. The field accepts a complete project-relative path when you want to place the file elsewhere.

A new PNG starts as one full-image frame. If a project PNG already has a valid same-name `.sprite.json` pointing to it, a new draft reuses that descriptor’s frame dimensions. Set the grid explicitly for a new multi-frame sheet.

In **Sprites → Sheet settings**, choose rectangular frame dimensions from 1 to 2048 px. The grid must divide the sheet exactly. **Atlas cells** shows the sheet with its frame grid; click a frame to pick it, and use the zoom slider or Ctrl+wheel to resize it, as in the Tilesets atlas. Pick cells and clips, then edit the frame duration box (drag, or click, type and press Enter); sprite durations deliberately remain 1–60000 ms. Invalid text is retained and blocks Save until corrected or discarded. **Set all** applies the current duration to a clip; **Ctrl+Z / Ctrl+Shift+Z** undo and redo outside text fields.

**File → Save Sprite** writes frame order, durations, and loop settings, not PNG pixels. The browser exports the same descriptor. Platformer uses `Transform2D` and `Sprite` to render its actors from packed artwork. Gameplay still chooses movement, facing, and state-based animation. In a native project manifest, optional `scene_watch` paths let **Live Run** reload game-authored dependencies such as sprite descriptors.


## Author a layered effect

In **VFX**, use **+** (also **File → New → VFX / particles…**) to create a project-relative `.vfx.json` path in an existing folder. Open existing effects from **Project Files** or **File → Open File…**; either selects **VFX**. Set the effect's name and duration, then use **Add layer** to choose an existing sprite from **Sprites**. Pick a static atlas cell or a named clip, set the layer's pixel offset and timeline start, and use **Move back** or **Move front** to order overlapping art. **Effect layers / emitters** and **Audio timeline** use the same collapsible section headers as Tilesets. A clip can also start at a nonzero time within its own animation.

To start from a PNG instead, choose **New layer from PNG…**. This opens the existing **Sprites** sheet picker. Choose a project PNG or, on Windows, use **Browse for PNG…** to import one. Set the frame grid, then select an atlas cell or author and select a named clip. **Save & bind cell** or **Save & bind clip** saves the sprite descriptor, adds that selection as a layer, and returns to the effect. Use **Save Effect** to persist the new layer.

Enable **Particle emitter** on any sprite/clip layer, or choose **Discs (no sprite)** in **Add layer** or **Sprite** for a particle layer drawn as up to four flat filled circles per particle (radius scale × particle size in whole pixels, 0 for a single pixel, each with its own alpha), the cheapest particle draw on handhelds. The ordered recipe has three collapsible groups: **Spawn** (point/circle/rectangle, burst, continuous rate, duration, capacity, seed, lifetime/speed/direction and initial scale/rotation), **Motion / forces** (gravity, drag and angular velocity), and **Over lifetime** (size multiplier and RGBA/alpha). It uses the SDK's bounded emitter and shared age-relative clip evaluation, not a second simulator or node framework. Opening an effect, or applying an edit, plays it at once without its audio cues, so effects that only emit over time show straight away; **Play effect** replays it with audio. Seeded Play/scrub is repeatable; **Preview emission (view only)** can stop future births while existing particles drain. Layer capacity is explicit, and the shared descriptor validator limits total capacity.

Routine visual changes apply on completed interaction (release / Enter), with **Apply visual edits / Discard visual edits** available for a pending transaction. Preview keeps the last applied valid recipe, validation retains invalid input locally, and Save/Close/Undo cannot quietly omit drafts. **Edit → Undo / Redo** restores completed visual edits. Add `Vfx2D` or `ParticleEmitter2D` to an entity with `Transform2D` and select the same `.vfx.json` asset to use the composition in a matching built-in player; game code owns playing/emitting triggers at runtime. The 2D **Scene Viewport** plays every placed emitter and effect whose `emitting`/`playing` is on, in runtime layer order and with the SDK's own drawing, looping finite effects on one viewport clock; saved changes to an effect restart it. Turn this off with **View options… → Play effects**. The editor redraws continuously only while a playing effect is in view.

To bind sounds, first save a cue file in **Audio**, then choose it under **Audio descriptor**, select **Add cue**, and set the cue ID and millisecond offset. **Play effect** runs the composed preview. Drag **Timeline (ms)** to inspect layers without firing sounds. **Stop effect** cancels playback and resets the preview to zero; any sound already playing can finish. Browser preview shows the art but does not audition WAVs. Use **Reload referenced assets** after changing a source sprite or audio descriptor.

Use **Show Text** for the same JSON descriptor and **Show Preview** to return; resolve visual drafts before switching editor families. **Save Effect** / **Save All** writes applied data, including effects in hidden tabs. Closing asks to save/discard; leaving the preview stops its timeline. Native WAV audition remains separate from browser visual preview.

For a smoke check, create the [Garden Walk effect from the SDK conventions](../docs/SDKConventions.md#authored-visual-effects). Open it from **Project Files**, scrub past 120 ms to see the overlapping fountain and gardener, then reorder the layers to confirm the change in paint order. On desktop, play from zero and listen for the immediate focus cue and delayed confirm cue. Save, close, and reopen the descriptor to confirm the layer order and cue bindings persist.


## Attach to an existing game

Start a Debug game with `blit dev` or pass `--bridge 127.0.0.1:8765`, then choose **File → Attach to Running Game…** and enter its local bridge address. The address field is only in the attach dialog; **Run**, **Live Run** and **Preview** start the game with `--bridge` and the editor connects to it automatically.

Omit `--project` and pass `--connect 127.0.0.1:6132` to attach immediately. With `--project`, `--connect` only selects the address for a managed Debug game; opening a project does not launch it.

Select a named entity in **Live**, pick a component, edit a supported field, and click **Apply**. Use **Game** to pause, resume, refresh entities (**F5**), or disconnect. The command box is in **Tools → Console**. Live edits do not rewrite project files. The game window remains separate.
