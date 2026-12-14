---
name: add-editor-panel
description: Add or rework an editor panel, tab, dialog or document type in the 32blit-sdk editor using the shared controls and the undo/dirty document model. Use before writing any new ImGui UI in editor/.
---

# Add an editor panel or tab

**Copy this:** the Input panel.
- `editor/input_panel.hpp/.cpp`: `InputBindingsEditor` with `split_pane`, `filter_input`, its own `undo_`/`redo_`, and `can_history` / `history`.
- `editor/bindings_document.hpp/.cpp`: the pure document logic.
- The test is `editor/tests/bindings_document_test.cpp` (`Editor.InputBindings`).
- It was wired in by commit `ef98f347`.

## Steps

1. **Split logic from drawing.** Parsing, validation and edits go in a plain class with no ImGui (like `BindingsDocument`), so a focused test can cover them. The ImGui class only draws and calls it.
2. **Draw only with the shared controls** (`docs/runbooks/editor-building-blocks.md`):
   - two panes: `split_pane` with a `SplitState` member;
   - numbers: `numeric_edit` / `numeric_pair`; live scrubbing only: `slider_field`;
   - toolbars: `compact_button`, `toolbar_next`, `toolbar_right`, `mode_button`; lists: `literal_selectable` and `selectable_row_background`; sections: `disclosure_tree_row`;
   - filter: `filter_input`; colours: `color_edit_button`; reset: `reset_icon_button`;
   - new files: a `NewFileDialog` member, opened from `trailing_add_tab_button` and from the empty-panel "+";
   - document tabs: `begin_tab` with a `###path` ID;
   - a 2D canvas: `CanvasView`;
   - saving: `publish_file` / `write_new_file`.

   `agent_check` warns when you use the raw ImGui call one of these replaces.
3. **Undo and dirty, the one model:**
   - every committed change is one undo step, pushed with `push_history(undo_, entry)`, and clears `redo_`;
   - expose `dirty()`, `can_history(bool redo)`, `history(bool redo)` and `save()`, and implement `DocumentCommands` (`document_commands.hpp`) for them;
   - never stage edits behind an Apply button;
   - typing inside a box is not an undo step until it commits (Enter or focus loss).
4. **Wire the panel in:**
   - add a `Workspace::PanelId`, and return true from `Workspace::edits_files` if it edits files;
   - add a case to the panel draw switch in `Editor::draw_panel` (`editor_app.cpp`), and open it with `workspace_.show(id, true)`;
   - register its `DocumentCommands` once in `Editor::add_document_commands` (`editor_commands.cpp`), which the `Editor` constructor calls: `commands_.add({Workspace::YourPanel}, std::make_unique<...>(...))`. The File and Edit menus, their shortcuts, Save All and `has_unsaved_files()` then dispatch to it. A panel of one-file tabs with the `SpriteAssets` API can use `TabbedAssetCommands<T>`.

   If the panel is a `Documents` kind (text, UI, audio, VFX, input), add a `Documents::Panel` value instead, map it in `DocumentPanelCommands::panel()` and add its panel ID to that registration.
5. **Test:**
   - one `editor_test(Name SOURCES tests/x_test.cpp ...)` in `editor/CMakeLists.txt`, written with `tests/check.hpp`, covering the document logic: edit, undo, redo, save round trip, and invalid input kept with an error;
   - ImGui interaction tests are possible: see `tests/numeric_field_test.cpp`.
6. **Docs.** Describe the panel for users in `docs/site/src/editor/<page>.md` and `editor/README.md`.

## Done when

- `python tools/agent_check.py <your files>` has no errors, and no `shared-control` warnings you can't justify.
- The `Editor.*` tests it lists pass.
- You launched the editor you just built (not an older staged copy) and used the panel: edit, Ctrl+Z, Ctrl+Shift+Z, save, reopen. The Edit menu names your file.
