---
title: Input bindings
nav_title: Input
order: 120
group: Panels
summary: Edit a game's named input actions without code: fallback buttons, keyboard keys and controller buttons, captured by pressing them, with validation against the game's declared actions.
---

The **Input** panel edits an input bindings file (`.bindings`). The file names the game's **actions** (such as `jump` or `move_left`) and says which controls trigger each one. Game code reads actions by name through `sdk::InputActions`, so you can change controls by editing data, without touching or rebuilding the code.

## How actions work

Each action can have:

- A **fallback button**: one of the 32blit buttons (`A`, `B`, `X`, `Y`, `DPAD_LEFT`, `MENU` and so on, or `none`). The fallback works on every device, including the handheld.
- **Keyboard** keys and **Gamepad** buttons. These apply in the desktop build. When an action has at least one key or controller button, the desktop build reads only those for it. An action with none keeps reading its fallback button.

A fallback can come from the file or from the game's code. A fallback row in the file wins over the code.

By convention, games load `assets/input.bindings`. The file is plain text, one row per line:

```text
# action fallback BUTTON: the 32blit button the action reads on every device
# action keyboard|gamepad control: list an action again to add an alternative
jump fallback A
jump keyboard Space
jump keyboard Z
jump gamepad a
pause fallback MENU
pause keyboard Escape
```

Comments and blank lines are kept exactly as they are when the panel edits the file.

## Create or open a bindings file

- Click **+** at the end of the Input tab row, or choose **File > New > Input bindings...**. The dialog suggests `assets/input`; click **Create** to make `assets/input.bindings`.
- Click a `.bindings` file in **Project Files** to open it in its own tab.

Each tab has **Save** and **Show Text**. **Show Text** opens the file as text; **Show Bindings** returns to the table.

## The bindings table

The table has one row per action and four columns. Hover a column header for a description.

![The Input panel showing Garden Walk's actions, with the problems list beside the table](../images/editor/input/input-panel.png)

| Column | Contents |
| --- | --- |
| **Action** | The action name, and a **...** button with **Rename...** and **Delete action** (or **Remove from file** for an action the code declares). |
| **Fallback button** | A dropdown of the 32blit buttons and `none`. The word after it says where the current value comes from: **file** (a row in this file) or **code** (declared by the game's code). |
| **Keyboard** | One line per key: a dropdown of key names, **Press** and **x**. **+ Key** adds a key. |
| **Gamepad** | The same for controller buttons. **+ Button** adds a button. |

Rows list the actions the game's code declares first, in declaration order, then the actions only this file names.

### Add an action

1. Click **+ Add action**.
2. Enter a **Name**. Names use ASCII letters, digits, `_`, `-` and `.`, and must be different from every action already listed. The dialog explains a name it cannot accept.
3. Choose a **Fallback button**, or `none`.
4. Click **Add** (or press <kbd>Enter</kbd>).

![The Add action dialog with a new action name](../images/editor/input/add-action-dialog.png)

The new action gets a fallback row. Add keys and controller buttons to it next.

### Bind keys and controller buttons

- Click **+ Key** or **+ Button** in an action's row. A **Press a control** window opens: press the key or controller button to add it. Press <kbd>Esc</kbd> or click **Cancel** to stop.
- Click **Press** beside an existing key or button to replace it the same way.
- Or open the dropdown and pick a name. Type in its filter box to narrow the list.
- Click **x** to remove that key or button from the action.

Keyboard capture only accepts keys, and gamepad capture only accepts controller buttons. A controller must be connected for gamepad capture; the window says when none is. If a control has no binding name, the window asks you to press another one.

![The Press a control window waiting for a key](../images/editor/input/capture-prompt.png)

An action can have any number of keys and buttons. Any of them triggers it.

### Change the fallback button

Open the **Fallback button** dropdown and choose a button, or `none` for no fallback. Not every handheld has the shoulder buttons `L`, `R`, `L2` and `R2`, and the original 32blit has none, so give the game another button for the same action there (see [The buttons](../start/input-actions.md#the-buttons)). For an action the code declares, the first entry, **Code fallback (BUTTON)**, removes the file's row so the game uses the fallback from its code again.

![The Fallback button list, here open in the Add action dialog, with the shoulder buttons L, R, L2 and R2 at the end](../images/editor/input/fallback-buttons.png)

### Rename or delete an action

Click **...** beside the action:

- **Rename...** changes the action name on every row of the file. If the code declares the action, the dialog reminds you to rename it in the code too, because the game looks it up by name.
- **Delete action** removes all of the action's rows. For an action the code declares, the item is called **Remove from file**: the action stays in the table because the code still declares it.

## Problems

The problems list sits beside the table, or below it when the panel is taller than it is wide. Drag the divider to resize it.

| Level | Examples |
| --- | --- |
| **Error** | A line that is not a valid row, an unknown key, controller button or fallback button name, or a second fallback row for one action. The game cannot load a file with errors, so it keeps its previous bindings. |
| **Warning** | A row that repeats another row, a control bound to two actions, or (when the code declares actions) an action that neither the code nor a fallback row declares. |
| **Note** | A fallback row that replaces a different fallback declared in the code. |

Unknown names are also shown in red in the table. Choose a name from the dropdown to fix them.

With no problems, the panel says **No problems. Save, then relaunch the game to apply the bindings.** Games normally read the file once, when they start.

## Actions declared in code

Games may also declare their actions in C++, with a fallback button for each. The registry exporter writes them into `registry.json`, and the panel reads them from there:

```cpp
#include "input_bindings.hpp"

const sdk::InputActionInfo game_actions[] = {{"jump", blit::Button::A}, {"pause", blit::Button::MENU}};
SDK_INPUT_ACTIONS(game_actions);
```

Declared actions appear in the table even before the file names them, with their fallback marked **code**. Until the game's registry has been built, the panel shows a note that declared actions will appear after the build. Declaring actions in code is optional: a fallback row in the file declares an action too.

## Data-first workflow

You can design the controls before any code exists:

1. Create `assets/input.bindings` and add every action with its fallback button and keys.
2. Save. Commit the file with the rest of the project data.
3. In the game, look up each action by the same name and load the file. The fallback buttons apply on every device; the keys and controller buttons apply in the desktop build.

```cpp
#include "input_actions.hpp"

sdk::InputActions input;
sdk::InputActions::Handle jump_action;

void setup_input() {
  jump_action = input.action("jump");
  input.load("assets/input.bindings");
}

void update_input() {
  input.update();
}

bool jump_pressed() {
  return input.pressed(jump_action);
}
```

Call `update()` once at the start of each game update, then read actions with `down()`, `pressed()` and `released()`. In a scene game, load the file with `game.project_asset_path("assets/input.bindings")` so the path is found from the project folder.

After that, changing controls is an edit in this panel and a restart of the game. See the tutorial [Input actions without code](tutorials/input-actions.md) and [Input actions](../start/input-actions.md).

## Undo and saving

Every change in the table is one undo step (**Edit > Undo**, <kbd>Ctrl</kbd>+<kbd>Z</kbd>). Save with **Save**, **File > Save Input Bindings** (<kbd>Ctrl</kbd>+<kbd>S</kbd>) or **File > Save All**.
