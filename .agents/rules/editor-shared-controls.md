---
description: Raw ImGui widgets in editor panels must go through the shared controls
condition: 'ImGui::(Drag|Input|Slider)(Float|Int|Double|Scalar)|ImGui::SplitterBehavior|ImGui::Color(Edit|Picker)[0-9]|ImGui::BeginTabItem\(|ImGui::TabItemButton\(|std::ofstream'
scope: "tool:edit(editor/**), tool:edit(**/editor/**), tool:write(editor/**), tool:write(**/editor/**)"
interruptMode: never
repeatMode: after-gap
---
You just called a raw ImGui widget (or `std::ofstream`) in editor code. The editor has one shared implementation of each:

| Raw call | Use instead |
|---|---|
| `DragFloat` / `InputInt` / ... | `numeric_edit` / `numeric_pair` (`numeric_field.hpp`) |
| `SliderInt` / `SliderFloat` | `slider_field` (`toolbar.hpp`), only for live scrubbing |
| `SplitterBehavior` | `split_pane` (`split_pane.hpp`) |
| `ColorEdit` / `ColorPicker` | `color_edit_button` (`toolbar.hpp`) |
| `BeginTabItem` | `begin_tab` (`tabs.hpp`) |
| `TabItemButton("+")` | `trailing_add_tab_button` (`toolbar.hpp`) |
| `std::ofstream` | `publish_file` / `write_new_file` (`project_file_publication.hpp`) |

The only exception is inside those shared files. See `docs/runbooks/editor-building-blocks.md`.
