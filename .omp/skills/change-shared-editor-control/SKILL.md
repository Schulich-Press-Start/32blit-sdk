---
name: change-shared-editor-control
description: Safely change a shared 32blit-sdk editor control or helper (numeric box, slider_field, split_pane, toolbar rows, filter box, colour button, NewFileDialog, CanvasView, layout_math). Use whenever a change touches editor/toolbar.hpp, numeric_field.hpp, split_pane.hpp, asset_path_ui.hpp, canvas_view.hpp, layout_math.hpp or tabs.hpp.
---

# Change a shared editor control

Shared controls draw dozens of fields. Earlier agents changed one for a single panel and broke the rest:
- `33f11563` removed every slider, and `d230f65e` had to restore them;
- a rewrite stored the drag origin as a `float`, so large integers jumped;
- labels were drawn off-screen;
- row heights, filter width and the `split_pane` border default changed for every caller.

## Steps

1. **Inventory the callers before you edit.** Write the list down, with the call site and what each one relies on (bounds, live update, format, width, ID):
   ```sh
   git grep -n "numeric_edit\|numeric_pair\|numeric_box" -- editor
   ```
2. **Add, don't change.** Prefer a new option with a default that keeps today's behaviour. Never remove a mode another call site uses: grep for it first. Never convert one kind of control into another across the editor (numeric box to slider, or back) unless the user asked for exactly that.
3. **Put the arithmetic in `layout_math.hpp`** (sizes, ratios, drag maths) and unit-test it in `Editor.LayoutMath`. Interaction belongs in `Editor.NumericField` (it drives ImGui with simulated mouse events; copy its `Harness`).
4. **Keep the contracts.**
   - Numeric box: invalid input is kept with an error and never clamped; commits on Enter, focus loss or drag release; one undo step; centred text; expressions accepted.
   - `slider_field`: live updates while dragging; Ctrl+click types a value.
   - `split_pane`: one `SplitState` per split; it picks rows or columns.
5. **Edit the helper, not a copy.** Don't rewrite the whole header (`numeric_field.hpp` has been rewritten whole twice); change only the lines that need it.

## Verify

- `python tools/agent_check.py editor/<helper>.hpp` lists every `Editor.*` test that includes the helper (11 of them for `toolbar.hpp`). Build and run all of them.
- In the editor you just built, open three call sites from your inventory, including one in a different panel from the one you changed, and use each control. Name them in your reply.
