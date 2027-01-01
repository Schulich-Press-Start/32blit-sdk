# Editor building blocks

Before you add a widget, helper or dialog in `editor/`, find the shared one below and call it. Every row here replaced code that was copied two to nine times and then drifted. `python tools/agent_check.py` warns (`shared-control`) when new editor code uses the raw ImGui call that a row covers.

If nothing fits, extend the shared helper: add an option, then update all its callers in the same change. Never add a second, near-identical helper next to it. Changing a shared control? Use the `change-shared-editor-control` skill first.

## Values and input

| I need… | Use | File | Test |
|---|---|---|---|
| A number the user types or drags (any field, bounded or not) | `numeric_edit<T>(id, type, current, next, width, speed, min, max)`: returns true with `next` set on a committed, in-range value; record one undo step, then write `next` | `numeric_field.hpp` | `Editor.NumericField` |
| Two numbers on one row (X/Y, W/H) | `numeric_pair` | `numeric_field.hpp` | `Editor.NumericField` |
| The box without the typed wrapper (inspector field drafts) | `numeric_box`, `numeric_text_input`, `NumericTextDraft` | `numeric_field.hpp` | `Editor.NumericField` |
| To know or drop uncommitted typed text (gate Save/Undo) | `numeric_pending(id)`, `numeric_discard(id)` | `numeric_field.hpp` | `Editor.NumericField` |
| Expression parsing and formatting (`2*8`, `/2`) | `normalize_numeric_expression`, `format_numeric_value` | `numeric_expression.hpp` | `Editor.NumericExpression` |
| A bounded value the user scrubs and sees update live (zoom, timeline, alpha cutoff) | `slider_field(id, value, min, max, format)` | `toolbar.hpp` | none; check on screen |
| Atlas or tileset zoom | `atlas_zoom_slider`, `atlas_zoom_wheel`, `fitted_atlas_zoom` | `atlas_zoom.hpp`, `layout_math.hpp` | `Editor.LayoutMath` |
| A colour with Apply/Cancel | `color_edit_button(id, float (&)[N], title)` | `toolbar.hpp` | `Editor.ColorPicker` |
| A named colour in a list or menu | `color_chip_selectable`, `rgb_color` | `toolbar.hpp` | none |
| A filter/search box that grows with its text | `filter_input(id, text)`; reserve the Sort button width beside it | `toolbar.hpp`, `layout_math.hpp` (`filter_box_width`) | `Editor.LayoutMath` |
| To test list text against a filter box | `matches_filter(text, filter)` (ignores case) | `toolbar.hpp` | none |
| A tooltip of the item just drawn | `item_tooltip(format, ...)` (wraps, and stays clear of the item and its neighbours; `ImGui::SetItemTooltip` does neither) | `toolbar.hpp`, `layout_math.hpp` (`tooltip_position`) | `Editor.LayoutMath` |
| What a component or field means | `component_help`, `field_help`, `field_tooltip`. Describe every new built-in component and field in `component_help.cpp`; the test fails until you do | `component_help.hpp`, `scene_field_widgets.hpp` | `Editor.ComponentHelp` |
| A picker for a component field that names a file | Add a row to `asset_field()`; the inspector and the prefab dialog then use `pick_asset` | `scene_field_widgets.hpp` | none |
| To say what an unfinished component still needs | Add a row to `companions` or `required` in `component_setup.cpp`; `component_need` reads them | `component_setup.hpp` | `Editor.ComponentSetup` |
| An Entity field picker | `resolve_entity_reference`, `entity_reference_value` | `entity_reference.hpp` | `Editor.EntityReference` |

**Numeric box vs slider.** The numeric box is the default for every document value: it's centred, accepts expressions, commits on Enter, focus loss or drag release, and keeps invalid input with an error instead of clamping it. Use `slider_field` only when live scrubbing is the point (zoom, timeline position, a cutoff). The user picks between them per field. Never convert one kind into the other everywhere; commits `33f11563` → `d230f65e` → `82b6c589` show the cost.

## Layout, lists and rows

| I need… | Use | File | Test |
|---|---|---|---|
| Two panes with a draggable divider (list above/beside properties) | `split_pane(state, SplitOptions{...}, draw_first, draw_second)`; keep one `SplitState` member per split; `choose_split_axis` picks rows or columns | `split_pane.hpp`, `layout_math.hpp` (`split_first_extent`) | `Editor.LayoutMath` |
| A row of small buttons in a panel or toolbar (dialogs and forms keep `ImGui::Button`) | `compact_button`, `toolbar_next` (wraps when full), `toolbar_right` (right-aligned group), `mode_button` (toggle), `remove_button` (centred cross), `compact_square_size` | `toolbar.hpp` | none |
| A file path or long name in a box or row | `begin_value_combo(label, value)` for a list, `fit_text(text, width, buffer)` elsewhere: cut in the middle, full text on hover | `toolbar.hpp`, `layout_math.hpp` (`shorten_middle`) | `Editor.LayoutMath` |
| The label of an inspector field | `field_label(label, trailing_width)` right before the value: beside it in a wide pane, above it in a narrow one | `toolbar.hpp`, `layout_math.hpp` (`label_column_width`) | `Editor.LayoutMath` |
| A label that fits a narrow panel | `labelled_item_width`, `wrapped_hint` | `toolbar.hpp` | none |
| A list row with user text (`#`, `%` shown literally) | `literal_selectable`, `selectable_row_background`, `editor_list_row_height` | `toolbar.hpp` | none |
| Collapsible rows and sections | `disclosure_tree_row`, `disclosure_separator_row`; `section_header` with `section_remove_button` for an inspector section | `toolbar.hpp` | none |
| A "reset to default" button beside a field | `reset_icon_button` (drawn arrow, not a glyph); reserve its width so boxes don't change size | `toolbar.hpp` | none |
| Centred text in an input | `centered_input_padding` | `toolbar.hpp` | none |
| Status messages over a viewport without taking layout space | `viewport_notices(min, max, {...})` | `toolbar.hpp` | none |
| A scrolling list inside a popup | `begin_popup_list` | `asset_path_ui.hpp` | `Editor.PopupList` |

## Tabs, panels and docks

| I need… | Use | File | Test |
|---|---|---|---|
| A document tab with a close button | `begin_tab(label, &open, flags)`; give the label a `###path` ID | `tabs.hpp` | none |
| The "Close unsaved file?" prompt when a dirty tab's close button is clicked | `unsaved_close_prompt(path, error, save)`, called each frame until it returns `CloseChoice::Close` or `Keep` | `tabs.hpp` | `Editor.UnsavedClosePrompt` |
| The "+" at the end of a tab bar, and the empty-panel "+" | `trailing_add_tab_button(tooltip)`; open a `NewFileDialog` from it | `toolbar.hpp` | none |
| A new dockable panel | Add a `Workspace::PanelId`, set `Workspace::edits_files`, draw it in `Editor::draw_panel`'s switch (`editor_app.cpp`), open it with `workspace_.show(id, true)` | `workspace.hpp/.cpp`, `editor_app.cpp` | `Editor.Workspace` |
| The saved per-project layout | `Workspace::to_json` / `apply_json` (all-or-nothing restore) | `workspace.cpp` | `Editor.Workspace` |

## Files and paths

| I need… | Use | File | Test |
|---|---|---|---|
| A "create a new project file" dialog | `NewFileDialog{title, folder, stem, suffix}`: `request(root)`, then `draw(root, extra, create)` each frame | `asset_path_ui.hpp` | `Editor.AssetPathSuggestion` |
| An import dialog that picks an existing project file, or a dialog that creates a folder outside the project | `NewFileDialog` with `Target::ExistingFile` (Import Tiled map) or `Target::NewFolder` (New Project); `close_on_create`, `busy`, `cancel` and the `draw(root, extra, create, footer)` overload keep a dialog open while background work reports | `asset_path_ui.hpp` | `Editor.AssetPathSuggestion` |
| Centre and size any modal | `center_creation_popup()` before `BeginPopupModal` | `asset_path_ui.hpp` | none |
| Name + folder inputs for one path | `input_asset_path` | `asset_path_ui.hpp` | `Editor.AssetPathSuggestion` |
| A suggested free file name | `suggested_project_file_path`, `project_file_with_suffix`, `project_file_has_suffix`, `project_file_input_name` | `project_file_publication.hpp` | `Editor.AssetPathSuggestion` |
| To validate a user path | `valid_relative_path`, `checked_relative_path`, `resolve_project_file` | `project_paths.hpp` | `Editor.ProjectFiles` |
| To create a folder in the project | `ensure_asset_folder` | `asset_folders.hpp` | `Editor.ProjectFiles` |
| To save over an existing file safely | `publish_file(path, bytes, unchanged)` / `StagedFile` (keeps POSIX mode, refuses if the file changed on disk) | `project_file_publication.hpp` | `Editor.ProjectFiles` |
| To create a new file (never overwrite) | `write_new_file` | `project_file_publication.hpp` | `Editor.ProjectFiles` |
| A bounded file read | `read_file_limited(path, limit, bytes)` | `project_file_publication.hpp` | `Editor.ProjectFiles` |
| Text documents (BOM, CRLF round trip, UTF-8 check) | `decode_text`, `encode_text`, `same_text`, `is_utf8_text` | `text_file.hpp` | `Editor.TextFile` |

## Undo, redo and dirty state (the document model)

Every editor document follows one contract. Don't invent a staged "Apply" flow: the Layers panel had one, and Ctrl+Z did nothing until the file was saved (removed in `33f11563`).

- **One commit, one undo step.** A value commits on Enter, focus loss, drag release or click. Typing inside a box is native text undo; Ctrl+Z is suppressed while `io.WantTextInput`.
- **Push history through `push_history(stack, entry)`** (`edit_history.hpp`, `history_limit` = 20), and clear the redo stack on a new edit.
- **A document with more than one kind of edit keeps them in one ordered history**, as `TilesetHistory` (`tileset_history.hpp`, test `Editor.TilesetHistory`) does for tile animation durations and terrain edits. Record the state before each change; a drag or a typing session in one box is one step.
- **A document kept as text uses `TextHistory`** (`text_history.hpp`, test `Editor.TextHistory`), as `Documents` does for UI layouts, audio cues, materials and plain text: change the text freely, and `settle()` records one step once no widget is active.
- **Scene edits go through `ScenePreview::edit(operation)`** (`scene_preview.hpp`). It snapshots, runs the operation, pushes undo on success, and restores the snapshot on failure. Map paint uses `map_history`.
- **Every document type implements `DocumentCommands`** (`document_commands.hpp`): `dirty()`, `save()`, `can_history(redo)`, `history(redo)`, `can_revert()`/`revert()`, and `unsaved()`/`save_all()` for Save All. A panel of one-file tabs with the `SpriteAssets` API uses `TabbedAssetCommands<T>`; `editor_commands.cpp` has `DocumentPanelCommands` and `SceneCommands`. Test: `Editor.DocumentCommands`. `save_problems()` lists the files `save_all()` could not save, with the reason and a way to show them; every start command depends on it.
- **Save/Revert/Undo/Redo act on `Workspace::edit_panel()`** through `commands_.active(panel)`. Register a new document type once, in `Editor::add_document_commands` (`editor_commands.cpp`, called from the `Editor` constructor): `commands_.add({panels...}, std::make_unique<...>(...))`. Save All and `has_unsaved_files()` then include it, in registration order.
- **Inspector component edits use `ComponentDraft<T>` and `component_fields`** (`component_draft.hpp`), test `Editor.ComponentDraft`. They apply immediately as one undo step (`998a9c81`). A 3D edit is refused only when it breaks a scene that worked and its component is complete (`accept_three_d_edit`).

## Canvases and previews

| I need… | Use | File | Test |
|---|---|---|---|
| A 2D canvas with wheel zoom at the cursor and middle-drag pan | `CanvasView` + `CanvasZoom`: `place`, `fit`, `wheel`, `start_pan_on_click`, `follow_pan`, `to_screen`, `content_x/y`, `claim_wheel` | `canvas_view.hpp` | `Editor.CanvasView` |
| A PNG preview with nearest scaling | `PreviewImage::load_png`, `PngPixels` | `preview_image.hpp` | `Editor.TilePreviewPixels` |
| To keep drawing something that moves on its own (playback, a clock, a fading notice) | `request_frame(ms)` each time it is drawn; `next_timed_frame_ms` for frame lists. The idle editor draws nothing, so without it the animation stops about half a second after the last input | `frame_pacing.hpp` | `Editor.FramePacing` |
| To show a result from another thread | `wake_editor()` on that thread, then read the result in `Editor::tick()` and return true | `frame_pacing.hpp` | `Editor.FramePacing` |
| To notice that a project file changed on disk | `project_files_changed`, or `project_files_listed` for added, removed and renamed files only (compare with the last value seen) | `file_watcher.hpp` | `Editor.FramePacing` |
| VFX playback in a panel | `VfxPlayback` (`reserve`, `bind`, `seek`, `visit`) | `vfx_playback.hpp` | none |
| 3D camera projection, rays and vector maths | `view3d::Projection`, `camera_basis`, `add/sub/mul/dot/cross/unit/rotate`; SDK-side `vec3d_math.hpp` | `three_d_view_math.hpp` | `Editor.Transform3DInteraction` |
| Map painting (stamps, rectangles, flood) | `visit_map_stamp`, `visit_map_rectangle`, `map_stamp`, `map_flood`, `LayerProperties` | `map_edit.hpp`, `tile_tools.hpp` | `Editor.MapEditing`, `Editor.TileTools` |
| Frame-duration lists | `draw_frame_timing_list` + `numeric_edit` | `frame_timing_controls.hpp` | none |
| Log line colouring | `log_level(line)` | `log_level.hpp` | `Editor.LogLevel` |
| Collision category names | `CollisionCategoriesDialog` | `collision_categories_dialog.hpp` | `Editor.ProjectResolution` |
| Units, tooltips, ranges, order and headings for a 3D component's fields | a `FieldHint` table, used by `draw_three_d_inspector` (see `ragdoll_hints`) | `ragdoll_inspector.hpp` | `Editor.RagdollInspector` |
| A button that tries something in the running game without touching the document | `RunningRagdolls`: queued console commands the editor sends over the bridge, with a reason while they cannot be sent | `ragdoll_inspector.hpp` | `Editor.RagdollInspector` |

## Known gaps (don't copy these patterns)

- None open: the sprite and tileset tabs use `begin_tab`, every create and import dialog uses `NewFileDialog`, and the Save/Undo dispatch goes through `DocumentCommands`.

## Verify

Build only the tests `agent_check` prints for your change (see [editor-sdk.md](editor-sdk.md) section 5 for the build directory). For visible changes, launch the editor you just built and check the panel on screen. A passing unrelated test is not verification.
