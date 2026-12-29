# Pip3D Physics Workshop

An original, editable 3D physics playground: a walled workbench, five falling collider shapes, two native constraints, a fixed-end rope over a raised bridge, and a small static parented arch. The saved scene is the simulation—not a screenshot, scripted fall, or game-only reconstruction. All meshes, colors, and the opaque 16×16 grid texture were created for this example; no ROM, commercial game, or user screenshot assets are included.

## Open and author

1. Open this folder as a project in the SDK editor. The manifest selects `scenes/playground.scene` and the committed `registry.json` makes the 3D/physics fields available before a native build.
2. **Save All**, then **Build & Run**. The source project has no bundled generic preview by default. Gravity, collision, constraints, and the rope come from saved scene data; the compiled game adds only the HUD and A/reset controls. A current generic scene player also runs the simulation without those C++ controls: copy its executable and DLLs into a project-local folder and set the platform's `preview_exe` to that executable to enable **Preview Viewport** and Pause/Step.
3. Inspect `drop_box`, `jump_ball`, `drop_capsule`, `drop_cylinder`, and `drop_tetra`. Edit their `RigidBody3D`, `Collider3D`, and `Velocity3D` values. Stop preview before changing authored starting poses; save and reopen to preserve those starting values rather than treating a falling body's published pose as a new design.
4. Inspect `distance_joint` and `point_joint`: `a`/`b` are entity references, written as `@entity_key` in the scene text. Their anchors are body-local coordinates. The distance bob begins 1.5 units from its pin; the beam's upper anchor meets a point 0.25 units below its pin, with the pin collider separated from the beam.
5. Inspect `decor_root` and its three children. Each child has `Parent3D parent=@decor_root` and a **static** rigid body. Moving/rotating the root moves the colored decorative arch as a hierarchy. The root's scale is uniform, and the children have ordinary local box scales.
6. Reuse the eight prefabs in `scenes/prefabs.scene`: `static_box`, `falling_box`, `bouncing_ball`, `falling_capsule`, `falling_cylinder`, `falling_tetra`, `point_beam`, and `static_pin`. New instances inherit render assets and scalar physics settings, which can be overridden on each entity. The catalogue has no game-specific component types.

The dark floor and low walls contain the dropped shapes. The cyan ball is the jump-control target; the gold sphere on the right is the distance-joint bob. The orange beam near the front-left pin demonstrates the native Point constraint. The back-left bridge sits just below the fixed rope endpoints, so gravity and finite-iteration rope solving can produce visible sag and node contact with the bridge.

## Build & Run controls

Use the editor's **Build & Run** for the custom HUD and input:

| Action | SDK button | Default desktop keyboard / controller |
| --- | --- | --- |
| Add upward speed to the cyan `jump_ball` | A | Z or U / controller A |
| Reset the authored scene | B | X or I / controller B |
| Reset the authored scene | MENU | Esc or 2 / controller Start |

A adds **6.5 world units/second** to `Velocity3D.y` on the press edge. Existing horizontal and angular velocity are preserved; repeated presses can add speed while airborne, subject to the native velocity limit. This is a real physics velocity edit, not a second movement system or animation. Preview Viewport does not run this game's A/reset controls.

Reset calls `game.open(bind_scene)`. It rereads the saved project and rebinds the named ball only after a successful transaction, because entity generations change on reload. A failed reset retains the active scene and shows `RELOAD FAILED / ACTIVE SCENE KEPT`; the SDK also writes the load diagnostic to the game log. Startup load failure uses the SDK's scene diagnostic display. Resource loading occurs at open/reload, not in Update or Render. Update calls `game.update(time)`, which advances `GameScene3D`; Render only draws current published poses and a fixed HUD.

## Desktop build and deployment

CMake 3.21+, a supported desktop C++ toolchain, and the SDK's SDL dependencies are required. The example finds an in-tree SDK automatically; for a copied project, set `32BLIT_DIR` to the SDK root. The `THREE_D` scene-game option enables the pinned Pip3D/PipCore implementation.

If accelerated SDL presentation shows a black game window on your machine, set `$env:SDL_RENDER_DRIVER="software"` in PowerShell before launching the game. This selects only the display presenter; Pip3D rendering and physics already run on the CPU. Don't launch the editor from that session: its UI runs about ten times slower on the software presenter, and its title bar says so. Use `Remove-Item Env:SDL_RENDER_DRIVER` to undo it.

From this directory, the default Windows manifest uses:

```text
cmake --preset windows
cmake --build build-windows --config Debug --target game
```

The editor runs `build-windows/Debug/game.exe`. For MSYS2 UCRT64, use `windows-mingw` from its configured toolchain environment; update the manifest's Windows `preset`, `build_dir`, and `exe` to `windows-mingw`, `build-mingw`, and `build-mingw/Debug/game.exe` respectively. Linux uses:

```text
cmake --preset linux
cmake --build build-linux --target game
```

The native `game_registry` target compiles the SDK's actual 3D and physics registrars and atomically refreshes the project-root `registry.json`. Scene-data staging depends on that export, so the built executable receives the same current catalogue as the editor. Refresh/reopen the editor after an SDK field-schema change. The normal scene-game build stages `assets/`, `scenes/`, and the manifest/catalogue beside the executable under `data/`.

A runtime bundle must contain a **real build**, not a renamed generic player or an unrelated executable. After building a release configuration on Windows:

```text
cmake --build build-windows --config Release --target game
cmake --install build-windows --config Release --prefix Runtime
```

The SDK install rules place the executable and SDL/runtime DLLs in `Runtime/bin/` and scene data in `Runtime/bin/data/`. The MinGW scene-game rules resolve the executable's actual transitive DLL imports; MSVC release-family runtime deployment uses the SDK's install rules. MSVC Debug builds require the matching local developer runtime and are not redistributable. `Runtime/` and build outputs are ignored; no absent or stale binary is represented as a working bundle in the source project. Rebuild/reinstall after editing assets for a refreshed standalone bundle.

## Shape and upstream limits

- Coordinates are world units, Y is up. `Collider3D.size_x/y/z` are **full box dimensions**; positive transform scale is baked into supported collider geometry. `radius` is a radius, and capsule/cylinder `half_height` is the central segment half-height. The capsule excludes its hemispheres from that field.
- The sphere rendering is intentionally low-poly, but the sphere collider is native spherical geometry. Capsule rendering uses eight radial segments. Cylinder rendering uses twelve segments to match the native polygonal cylinder approximation; it is **not** an analytic cylinder collision primitive.
- `assets/mesh/tetra.mesh.json` contains **exactly four vertex positions**: `(0.6,0.6,0.6)`, `(-0.6,-0.6,0.6)`, `(-0.6,0.6,-0.6)`, and `(0.6,-0.6,-0.6)`. The mesh is also the exact authored convex input—there is no sampling, approximate hull-fitting fallback, or duplicate face-vertex input. General native convex input is bounded to 4–32 points and must form a valid bounded hull.
- `Joint3D.kind=0` is the native scalar Distance constraint; frequency zero selects its rigid path. `kind=1` is native Point, implemented as a zero-rest-length scalar distance constraint. It is **not** a full three-axis ball joint, hinge, motor, or angular-limit solver. No rigid connector is rendered between pins and bodies.
- The rope is the native independent Verlet rope, bounded to **63 segments/64 nodes**. Its endpoints here are fixed in world space; it does not pull the pins or rigid bodies. Collisions project nodes one-way: spheres use spherical projection, other native collider shapes use oriented-box approximations. There is no segment/self collision or physical rope thickness. `radius` controls visualization only. Initialization uses the endpoint span as rope rest length; there is no authored extra-slack field. `iterations=4` deliberately leaves finite-solver sag; higher values make this fixed-span rope more taut. It is not an exact cable solver.
- The native rigid-body ceiling is **48 bodies and 24 constraints**. Scene preparation reports unsupported or exhausted resources instead of replacing a working scene. Dynamic speed limits are 40 world units/second and 15 radians/second. `Velocity3D.angular_*` is **world radians/second**, unlike local degree-based `Motion3D.angular_*`.
- Dynamic bodies cannot also have an enabled `Motion3D` writer. A dynamic body's parent must admit representable rigid/uniform-scale world motion; nonuniformly scaled/sheared parent combinations that cannot be expressed as local TRS are rejected, not silently flattened. Nonuniformly scaled spheres/capsules are not ellipsoids. This example keeps dynamic bodies unparented and uses hierarchy only for static decorative boxes.
- Buoyancy is intentionally omitted: upstream samples lower box corners and skips spheres. Its approximation is not an accurate displaced-volume water simulation. This scene does not substitute a scripted floating object for that missing accuracy.
- Upstream contains **no general skeleton/skinning, skeletal animation clip, or ragdoll implementation** at the pinned published revision. The static arch hierarchy is not a skeleton. No fake animation or ragdoll assets are advertised here.

## Project contents

- `game.cpp`: complete compiled scene adapter, upward-velocity control, transactional reset, diagnostics, and allocation-free game-side HUD/update logic.
- `scenes/playground.scene`: saved starting camera, one directional light, one point fill light, bodies, joints, rope, and static hierarchy.
- `scenes/prefabs.scene`: reusable authored catalogue.
- `assets/mesh/`: original version-1 JSON geometry with explicit normals, UVs, and triangle indices; these descriptors are the editable mesh sources.
- `assets/material/` and `assets/texture/`: original flat-color materials and opaque grid texture.
- `registry.json`, manifest, presets, and CMake: editor discovery, real native registration export, platform build/run, and normal scene-data staging.
