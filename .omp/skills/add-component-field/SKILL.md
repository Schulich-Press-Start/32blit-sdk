---
name: add-component-field
description: Add or change a field on an ECS component end to end in 32blit-sdk - struct, SDK_COMPONENT, scene round trip, registry.json regeneration, editor inspector and focused tests. Use for any change to a reflected component (built-in in libs/world or a game's own).
---

# Add a component field end to end

**Copy this:** commit `6edcab9e`, which added `BoxCollider2D::mask`. One exception: that commit hand-edited the `registry.json` files, and three of them stayed stale. Regenerate them instead (step 5).

## Steps

1. **Declare the field** with a default and a doc comment above it.
   - Built-in components live in `libs/world/registry.hpp` (2D) or `libs/world/three_d_components.hpp` / `physics_3d_components.hpp` (3D). A game's own component lives in its header (for example `examples/team-pong/paddle.hpp`).
   ```cpp
   /// @brief The categories this collider detects, one bit per category. The default detects every category.
   uint32_t mask = UINT32_MAX;
   ```
   - Allowed types: `float`, `int32_t`, `uint32_t`, `bool`, `sdk::Entity`, `char[sdk::string_field_size]` (23 bytes of text), `char[sdk::path_field_size]` (a project-relative path), or an `enum class X : uint32_t` with a `field_choices_of<X>` specialisation (see `libs/world/three_d_components.cpp`). Never use a bare `uint32_t` whose meaning lives in a comment.
   - A component has at most `sdk::max_component_fields` (18) fields.
2. **Add the field to `SDK_COMPONENT`** in the one `.cpp` that registers the type: `libs/world/registry.cpp`, `three_d_components.cpp`, `physics_3d_components.cpp`, or the game's `.cpp`. Append it at the end. Scenes store fields by name, so older scenes without the field keep the default.
3. **Use it at runtime.** Read it with `world.get<T>(entity)` at the point that needs it. Don't cache the pointer across reloads.
4. **Editor.**
   - The inspector shows reflected fields automatically: numbers through `numeric_edit`, enums as choices, `Entity` through the shared entity picker.
   - A built-in component (one declared in namespace `sdk`) needs no editor list: `read_scene_metadata` in `editor/scene_metadata.hpp` back-fills every registered built-in and its fields into an older `registry.json`. A game's own components are never back-filled, so their registry must be regenerated.
   - A field that needs a special widget (like the mask checkboxes) goes in `editor/scene_field_widgets.cpp`, called from the inspector in `editor/scene_inspector.cpp`. Build it from the shared controls in `docs/runbooks/editor-building-blocks.md`, and commit it as one undo step.
5. **Regenerate `registry.json`** for every tracked project that uses the component. For a built-in, that's every project.
   ```sh
   python tools/agent_check.py libs/world/registry.cpp   # its notes name each project's blit_component_metadata target
   cmake --build <that project's build dir> --target <target>
   # then copy the registry.json the target writes over the tracked examples/<project>/registry.json
   ```
   Never hand-edit `registry.json`. `agent_check` compares every tracked registry with the `SDK_COMPONENT` sources.
6. **Tests:**
   - one scene round trip, plus the default when the field is absent: `libs/world/tests/scene_test.cpp`, `TEST(Scene, ColliderMaskRoundTripsAndDefaultsToEveryCategory)`;
   - one test of the behaviour the field controls (`collision_query_test.cpp`, `overlap_tracker_test.cpp`);
   - an editor test only if the editor gained logic (`Editor.SceneMetadata`, `Editor.ComponentDraft`).

   Don't add a test that only restates the `SDK_COMPONENT` line or pins a default.
7. **Docs.** Update the field in `docs/SDKConventions.md` and in `docs/site/src/api/world.md` (or the matching page).

## Done when

- `python tools/agent_check.py <your files>` has no errors and no `registry` warning.
- The `Registry.`, `Scene.` and `RegistryExport.` tests it lists pass, and so do the behaviour tests.
- You opened a scene in the editor you just built and edited the field: one Ctrl+Z reverts it, and saving writes it.
