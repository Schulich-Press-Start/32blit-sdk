---
title: Input actions without code
nav_title: Input actions
order: 10
summary: Change which keys and controller buttons control a game by editing its input bindings in the Input panel, then try the result, without changing any code.
---

Games built with `sdk::InputActions` read named **actions** such as `move_left` or `menu` instead of fixed keys. Which keys and buttons trigger each action is data in `assets/input.bindings`. In this tutorial you change Garden Walk's controls in the **Input** panel and try them in the game. You do not change any code.

You will need:

- The desktop editor, with a C++ build toolchain for **Build & Run** (see [Building](../../start/building.md)).
- A copy of `examples/garden-walk` from the SDK. Work on a copy so the original example stays unchanged.

## 1. Open the bindings

1. Choose **File > Open Project...** and select your copy of the `garden-walk` folder.
2. Choose **File > Open File...**, type `assets/input.bindings` and click **Open**. (You can also click the file in **Project Files**.)

The file opens in the **Input** panel. Each row is an action that the game reads. The game's code reads `move_left`, `move_right`, `move_up`, `move_down`, `route`, `menu`, `ui_accept` and `ui_back`.

Look at the `menu` row:

- **Fallback button** is `MENU`, marked **file**. On the handheld, the MENU button opens the pause menu.
- **Keyboard** lists `Escape` and `2`. In the desktop build, either key opens the pause menu.
- **Gamepad** lists `start`. On a controller, Start opens it.

## 2. Add a key by pressing it

Make the space bar confirm menu choices, as well as <kbd>Return</kbd> and <kbd>Z</kbd>:

1. In the `ui_accept` row, click **+ Key** under **Keyboard**.
2. A window asks you to press a key. Press <kbd>Space</kbd>.

![The Press a control window, waiting for a key for ui_accept](../../images/editor/tut-input/capture-space.png)

`Space` appears as a new line in the row. If you pressed the wrong key, click **Press** beside it and press the right one, or click **x** to remove it. <kbd>Esc</kbd> cancels the window without adding anything.

![The ui_accept row with Space added below Return and Z](../../images/editor/tut-input/space-added.png)

## 3. Change a key from the list

You can also pick a key name without pressing it. Make <kbd>P</kbd> open the pause menu instead of <kbd>Escape</kbd>:

1. In the `menu` row, open the dropdown that shows `Escape`.
2. Type `P` in the filter box at the top of the list, then choose `P`. The filter keeps every key name that contains the letter, and `P` itself is first.

![The key list of the menu row, filtered with P](../../images/editor/tut-input/key-filter.png)

## 4. Remove a key

The `menu` action is also bound to the <kbd>2</kbd> key. Remove it: click **x** beside `2` in the `menu` row.

## 5. Check for problems

The problems list is beside the table. Garden Walk already has two warnings: <kbd>Z</kbd> and the controller's `a` button trigger both `route` and `ui_accept`. That is on purpose, because the game reads `route` while walking and `ui_accept` only in menus.

Bind another shared key to see a new warning: click **+ Key** in the `route` row and press <kbd>Return</kbd>. The list adds a **Warning** that `Return` also triggers `route`, because `ui_accept` uses it too.

![The route row with Return added, and three warnings in the problems list](../../images/editor/tut-input/problems.png)

Click **x** beside the new `Return` in the `route` row. The list goes back to the two warnings about `Z` and `a`.

## 6. Save and try it

1. Choose **File > Save All** (<kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>S</kbd>).
2. Click **Build & Run** on the menu bar. The first build takes a few minutes; progress appears in **Tools > Build / Game Log**.
3. In the game window, press <kbd>P</kbd>: the pause menu opens. Press <kbd>Space</kbd> to choose the highlighted item, **Resume**. <kbd>2</kbd> and <kbd>Escape</kbd> no longer open the menu.

![Garden Walk with the pause menu opened by the P key](../../images/editor/tut-input/game-paused.png)

The hint `ESC: PAUSE` at the top of the game screen does not change, because the game draws that text itself.

The game's code did not change. It still asks for the `menu` and `ui_accept` actions by name, and the bindings file decides which keys those are. Rebuilding was not required for the change: the game reads the file when it starts, so restarting the game is enough after the first build.

## Undo and the text view

Every change is one undo step: **Edit > Undo** (<kbd>Ctrl</kbd>+<kbd>Z</kbd>). Click **Show Text** to see the file as text. Each binding is one line, such as `ui_accept keyboard Space`, and the panel keeps your comments.

## Try next

- Change the `route` fallback button from `A` to `Y` in its **Fallback button** dropdown. The handheld then uses Y for that action.
- Click **+ Button** in a row and press a button on a connected controller.
- Click **+ Add action** to add an action for a feature your game does not have yet. The game ignores actions its code does not read, so you can plan controls before writing the code.

Every control of the panel is described in [Input bindings](../input.md).
