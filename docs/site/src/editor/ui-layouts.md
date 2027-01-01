---
title: UI layouts
order: 90
summary: Build menus and HUD panels from panels, labels and buttons in a .ui.json layout, with zoom, pan and a style inspector.
---

A UI layout (`.ui.json`) is a fixed-size canvas of widgets: panels, labels and buttons. The game draws it and handles focus; button IDs tell your code what was activated.

## Create a layout

Open **UI** (dock **+** > **UI**) and click **+**, or choose **File > New > UI layout...**. Choose the path and click **Create**. A new layout is 320 x 240 pixels with no widgets.

## The canvas

The left side shows the layout as the game draws it, including the chosen font.

| Action | How |
| --- | --- |
| Select a widget | Left-click it. Click empty space to clear the selection. |
| Move a widget | Left-drag it. |
| Zoom | Scroll the mouse wheel; the point under the pointer stays in place. |
| Pan | Drag with the middle button. |
| Reset the view | **Fit View**. |

The size of the layout is shown next to **Fit View**. The selected widget has a coloured outline.

## The inspector

| Control | Meaning |
| --- | --- |
| **Canvas size (w / h)** | Size of the whole layout in pixels. |
| **Font** | A `.font` file in the project, or **Built-in (minimal_font)**. |
| **Add Widget** | Add a **Panel**, **Label** or **Button** in the middle of the canvas. |
| **Widget** | Select a widget by its ID. |
| **ID** | The widget's name. It must be unique; game code receives a button's ID when it is activated. |
| **Position (x / y)**, **Size (w / h)** | Exact bounds in pixels. |
| **Layer** | Lower layers draw in front. Widgets on the same layer draw in list order. |
| **Text**, **Wrap text** | Label and button text. With **Wrap text**, words wrap to the widget's width; a message says when the text still does not fit. |
| **Enabled** | A disabled button cannot be focused. |
| **Initial focus** | (Buttons) The button that has focus when the menu opens. Without it, the first enabled button does. |
| **Style** | **Fill color**, **Border color** and (labels and buttons) **Text color**, each with alpha. **Reset** returns a colour to its default. |
| **Remove Widget** | Delete the selected widget. |

**Show Text** shows the layout as JSON; **Show Preview** returns. **File > Save UI Layout** saves it. **Edit > Undo** (<kbd>Ctrl</kbd>+<kbd>Z</kbd> outside text boxes) reverses each change, including **Remove Widget**; a whole drag is one step.

## Use a layout in a game

- In a 2D or 3D scene, add an entity with a `ScreenUi` component that points at the layout to show it over the game. The game opens and closes it; see the `ScreenUi` fields in [Entities, prefabs and the inspector](entities.md).
- In code, `sdk::UiScreen` loads a layout, moves focus and reports the activated button ID.

Relaunch the game after saving to see the changes.
