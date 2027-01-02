---
title: Entities, prefabs and the inspector
order: 50
summary: Create entities and prefabs, add components, edit fields in the inspector, and understand overrides, resets and numeric boxes.
---

## Concepts

- An **entity** is one object in a scene. It has a **key** that is unique in the scene. At runtime the game finds it by its `Name`, which defaults to the key.
- A **component** is a block of data on an entity, such as `Transform2D` (position) or `Sprite` (artwork). Components hold data only. Game code, or the built-in scene player, decides what the data does.
- A **prefab** is a reusable starting set of components and values. An entity created from a prefab is an **instance**. It uses the prefab's values until you override them.

A field value comes from the first of these that sets it:

1. A local value on the entity (an **override**).
2. The prefab the entity was created from.
3. The component's default from C++.

The list of components and their fields comes from the project's component registry (`registry.json`). Built-in components are always available. Games can add their own with `SDK_COMPONENT`; see [Custom components](#custom-components).

## The Entities panel

**Entities** lists the entities of the scene that was last active in **Scene Viewport**. The header shows the scene file and its state (**Authoring · Saved** or **Authoring · Unsaved**).

![Entities with the player selected and its inspector below](../images/editor/inspector-player.png)

| Control | Action |
| --- | --- |
| **Scene actions...** | **Reveal viewport** switches the main dock back to this scene. **Expand components** and **Collapse components** open or close every component section in the inspector. When there are pending inspector edits, **Apply all inspector edits** and **Discard all inspector edits** also appear. |
| **Add entity...** | Creates an entity. Enter a **Key**, choose a **Prefab** or **None**, and click **Create**. Or pick a file under **Or add a file to the view**: **Add sprite...** in a 2D scene, and also meshes and UI layouts in a 3D scene. The entity appears in the middle of the view with the components it needs, named after the file. |
| **Sort: Scene order** / **Sort: Name** | Changes only how the list is sorted, not the scene. |
| **Filter** | Shows only entities whose name, key or folder contains the text. Capital letters do not matter. |

![The Scene actions menu](../images/editor/scene-actions-menu.png)

Click a row to select the entity. The viewport selects it too, and selecting a marker in the viewport selects its row. Hover a row to see its key, prefab and source file. Prefab instances are marked `[prefab]`. Entities that come from an included scene are read-only and are labelled as such: open their source scene to edit them.

Right-click a row for **Frame in viewport**, **Move earlier**, **Move later**, **Move to folder...**, **Rename...** and **Delete**. With **Sort: Scene order** you can also drag a row up or down; a line shows where it will go. The order is saved in the scene file and can be undone.

### Folders

Right-click an entity and choose **Move to folder...**. Type a folder name such as `Props`, or a path such as `World/Props` for nested folders, or pick an existing folder from the list, then press <kbd>Enter</kbd> or **Move**. **No folder** takes the entity out of its folder. You can also drag an entity onto a folder row. Folders only organize the list: they are not components and do nothing in the game.

## The inspector

The lower half of **Entities** (and of **Prefabs**) is the inspector for the selected object. Drag the divider between the list and the inspector to give either more room.

The inspector header shows the key, the source file and line, and a **...** button with the object actions: **Rename key...**, **Duplicate entity...** and **Delete entity**.

![The object actions menu of the selected entity](../images/editor/entity-object-actions.png)

Below the header:

- **Prefab:** the prefab of an instance.
- **Add Component** lists every component in the registry that the entity does not have yet: the game's own first, then the ones for this kind of scene. Type in the filter to search names and descriptions, such as `sound`, and press <kbd>Enter</kbd> to add the first match. Hover a component to read what it does.
- One collapsible section per component, with the transform first. A section inherited from a prefab is titled, for example, **Sprite (Prefab)**.

![The Add Component list](../images/editor/add-component-list.png)

An open component section has one row per field, and a cross at the right end of its header that removes the component. Removing is one undo step. A component that comes from a prefab can only be removed on the prefab. Removing a local copy of a prefab component brings back the prefab's values.

A component that is not finished says what it still needs, such as **Choose the skeleton file.** When that is another component, a button adds it. You can set the values in any order.

### Field rows

A field's name is beside its value, or above it when the panel is narrow. Hover the name to read what the field does, with its unit and range. The last line says where the value comes from:

| Name | Last line of the tooltip | Meaning |
| --- | --- | --- |
| Bright | **Set here** | This entity sets the value. |
| Dim | **From the prefab crate** | The value comes from the prefab `crate`. |
| Dim | **Default value** | Nobody sets the field, so the C++ default applies. |

A value set here has a reset button (the circular arrow) at the end of the row. Hover it to see the value you will get back, for example "Remove this local override. Destination: 0". Clicking it removes only that field's override. An empty text value is a real override and is different from no override.

![Transform2D with x set locally and its reset button](../images/editor/inspector-local-override.png)

Changing an inherited value creates a local override only when the value really changes.

Fields are edited according to their type:

- Numbers use [numeric boxes](#numeric-boxes).
- Booleans are checkboxes. Named choices (enums) are dropdowns. Both apply on click.
- Asset fields, such as `Sprite.asset` or `Lod3D.mesh_1`, are dropdowns that list matching project files. Dependent fields, such as `Sprite.clip` or `Animator3D.clip`, list the clips of the chosen asset.
- A colour stored as `r`, `g` and `b` has a **Color** swatch above its numbers. Pick a colour and click **Apply**; it is one undo step.
- Text fields apply when you press <kbd>Enter</kbd> or leave the box.

Every applied change is one step in the scene's undo history. Nothing is written to disk until you save the scene.

### Numeric boxes

All numeric values in the editor use the same box:

- Drag left or right on the box to scrub the value. The whole drag is one undo step.
- Click the box to type a value. The box accepts arithmetic: `+`, `-`, `*`, `/`, `%`, parentheses, and decimal or exponent numbers. For example, `16*12+8` gives 200.
- Press <kbd>Enter</kbd> or click elsewhere to apply. Typing alone applies nothing.
- If the text is not valid, or the result is out of range for the field, the box keeps your text and shows the reason under it. The value is never clamped or dropped silently. Fix the text, or discard it with <kbd>Ctrl</kbd>+<kbd>Z</kbd> outside the box. Save refuses to run while a box holds invalid text.

![Typing an expression into the x field of Transform2D](../images/editor/numeric-expression.png)

### Sliders

Bounded values with a fixed range, such as palette zoom, image zoom, a material's alpha cutoff or the effect timeline, are sliders. Drag the slider to change the value, or <kbd>Ctrl</kbd>+click it to type an exact number. Slider values are clamped to the range.

## Prefabs

**Prefabs** works like **Entities** for the prefabs defined in the scene, with the same **Sort: Scene order** / **Sort: Name** toggle and **Filter** above its list. Each panel remembers its own sort.

1. Click **Add prefab...**, enter a key such as `crate` and click **Create**.
2. Use **Add Component** to add components. The dialog lists each field with its C++ default. Check a field to give the prefab its own value; unchecked fields keep the default. Click **Add**.
3. Select the prefab to edit its values in the inspector. **Scene Viewport** shows it on its own, with its model or sprite and its collision, until you click **Back to scene**. See [Set up a prefab](collision.md#set-up-a-prefab).

![The Add Sprite dialog for a prefab, with field checkboxes and defaults](../images/editor/prefab-add-component-dialog.png)

To place an instance, choose the prefab in **Add entity... > Prefab**. Each instance is a separate entity. Its inspector shows inherited values as **Prefab: crate** until you override them.

![A prefab with a Sprite component](../images/editor/prefab-inspector.png)

![An instance of the prefab: the Sprite section is inherited](../images/editor/prefab-instance-inspector.png)

> Note: When a component has many fields, the Add dialog's field list scrolls inside the dialog; **Add** and **Cancel** stay visible at the bottom.

## Rename a key

Select the entity or prefab and choose **Rename key...** in the inspector's **...** menu, or right-click an entity row and choose **Rename...**. The dialog shows the current key and the file that defines it. Enter the new key and choose **Save All & Rename**.

The rename saves every open editor first, then updates the definition and all saved references in the project, including scenes that are not open. Renaming an entity also updates its default `Name`, unless you set a different `Name` yourself. Text fields that merely contain the old key, C++ code such as `world.find("old_name")`, assets and file names are not changed.

**Edit > Undo Project Rename** and **Redo Project Rename** reverse or repeat the whole rename. Before you cross a rename in the history, undo the later edits in the affected scenes and save. Ordinary <kbd>Ctrl</kbd>+<kbd>Z</kbd> does not cross a rename.

Entity keys and prefab keys are separate: an entity and a prefab can share a key.

## Place a sprite by dragging

Drag a `.sprite.json` from **Project Files** onto a writable 2D scene in **Scene Viewport**. The drop creates one entity with `Transform2D` at the drop position and `Sprite` set to that asset. It respects **Snap** and is one undo step. Leave `clip` blank to use the first clip.

## Common 2D components

| Component | What to set |
| --- | --- |
| `Transform2D` | `x`, `y` in world pixels. Dragging an entity's marker in the viewport sets these. |
| `Sprite` | `asset` is the descriptor path without `.sprite.json` (for example `assets/gardener`). `clip` names an animation, or blank for the first. `offset_x`, `offset_y` place the top left corner relative to the entity. `flip_x` mirrors the frame. |
| `BoxCollider2D` | `width`, `height` and `offset_x`, `offset_y` describe a rectangle relative to the entity. The selected entity shows it as an orange outline. `category` says what kind of thing the box is; `mask` says which categories it detects. See [Set up collision](collision.md). |
| `Camera2D` | A fixed view centred on the entity, or set `follow` to an entity reference such as `@player`. `clamp_to_map` defaults to true. Selecting a camera shows its frame in the viewport. |
| `Vfx2D`, `ParticleEmitter2D` | Choose a `.vfx.json` asset. See Effects and particles. |

![A selected entity in the viewport with its collider outline](../images/editor/viewport-selected-entity.png)

### BoxCollider2D categories

Choose **File > Collision Categories...** to name the 32 collision categories. The dialog lists the names with their category numbers:

- **Add Category** adds a name with the next number. Type in a row to rename it.
- The arrows move a name up or down, and the cross removes it. The categories after a removed one move up one number.
- **Save** writes the names to `collision_categories` in `blit-project.json`, leaving its other settings alone. Names must be unique and not empty.

The inspector shows the new names straight away, without reopening the project.

Colliders store the category number, not the name. After you move or remove a name, the dialog warns you: existing colliders keep their numbers, so they show a different name. Check their `category` and `mask` afterwards.

![The Collision Categories dialog with three named categories](../images/start/first-game/collision-categories.png)

**BoxCollider2D > category** offers the names in a dropdown. **BoxCollider2D > mask** shows one checkbox per named category, plus the unnamed numbers under **Categories N-31**. **All** and **None** tick or clear every category. A box detects another box when its mask has the other box's category ticked. The default mask has every category ticked.

The game decides what a detected box means; a category or mask alone does not make an object solid. Code that calls `OverlapTracker::update(entity)`, `sdk::sweep_entities(world, entity, delta)` or `GameScene::sweep(entity, delta)` uses the entity's mask; code that passes its own mask ignores it. See [Collider masks](../api/world.md#collider-masks).

### Door fields

For the built-in `Door`, and any game component with a `scene` and an `arrival` field, the inspector offers the project's `.scene` files and the named entities with `Transform2D` in the chosen saved scene. Save the destination scene before you pick an arrival marker.

## Custom components

Components a game declares with `SDK_COMPONENT` appear in the editor once they are in the project's registry:

1. Build the project's registry exporter target.
2. Copy `<build-dir>/registry.json` over the project's `registry.json` (or point the manifest's `registry` at it).
3. Reopen the project.

Scenes that use custom components need **Run**. The generic player used by **Preview** only knows the built-in components.
