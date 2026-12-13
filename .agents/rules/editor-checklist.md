---
description: Checklist for any change under editor/ (shared controls, undo model, tests)
condition: '.*'
scope: "tool:edit(editor/**), tool:edit(**/editor/**), tool:write(editor/**), tool:write(**/editor/**)"
interruptMode: never
repeatMode: once
---
You are changing the editor. Before the next edit:

1. **Use the shared building block.** Numbers: `numeric_edit` / `numeric_pair`. Live scrubbing: `slider_field`. Two panes: `split_pane`. Tabs: `begin_tab` and `trailing_add_tab_button`. New files: `NewFileDialog`. Saves: `publish_file`. Colours: `color_edit_button`. 2D canvases: `CanvasView`. The full list is in `docs/runbooks/editor-building-blocks.md`. Extend a shared helper for every caller; never copy it.
2. **One commit is one undo step** (Enter, focus loss, drag release), pushed with `push_history`. Scene edits go through `ScenePreview::edit`. There is no staged Apply. A new document type must be wired into the Save/Undo dispatch in `editor_commands.cpp`.
3. **Changing a shared control** (numeric box, slider, split pane, toolbar rows, filter box)? Read skill `change-shared-editor-control` first, and check every call site.
4. **Done** means: `python tools/agent_check.py <files>` is clean, the `Editor.*` tests it lists pass, and you checked the change in the editor you just built.
