---
title: Input actions
order: 70
summary: Named actions instead of fixed buttons, the input.bindings file format, fallback rows and reading actions in code.
---

An input action is a name such as `jump` or `menu` that your code reads instead of a fixed button. A data file maps each action to a 32blit button and, on the desktop, to keyboard keys and controller buttons. Players and designers can then change the controls without touching C++.

Include `input_actions.hpp`. It works on every port.

## The buttons

These are the 32blit buttons, which devices have them, and the keys and controller buttons that press them on the desktop and in the browser:

| Button | Devices | Keyboard | Controller |
| --- | --- | --- | --- |
| `DPAD_UP`, `DPAD_DOWN`, `DPAD_LEFT`, `DPAD_RIGHT` | All | Arrow keys or <kbd>W</kbd> <kbd>S</kbd> <kbd>A</kbd> <kbd>D</kbd> | D-pad |
| `A`, `B`, `X`, `Y` | All | <kbd>Z</kbd> <kbd>X</kbd> <kbd>C</kbd> <kbd>V</kbd> or <kbd>U</kbd> <kbd>I</kbd> <kbd>O</kbd> <kbd>P</kbd> | A, B, X, Y |
| `HOME` | Most; the system may use it | <kbd>1</kbd> | Back |
| `MENU` | Most; the system may use it | <kbd>2</kbd> or <kbd>Esc</kbd> | Start |
| `JOYSTICK` | Devices with a stick you can press | <kbd>3</kbd> | Left stick press |
| `L`, `R` | T113 handheld, Miyoo Mini Plus (its L1 and R1) | <kbd>G</kbd> <kbd>H</kbd> | Left and right shoulder buttons |
| `L2`, `R2` | Miyoo Mini Plus only | <kbd>B</kbd> <kbd>N</kbd> | Left and right triggers |

The original 32blit and the Pico boards have no shoulder buttons. Your code still builds there, but `L`, `R`, `L2` and `R2` are never pressed.

Use `L` and `R` for important actions, treat `L2` and `R2` as a bonus, and give every action another button if the game should run on the original 32blit. An action has one fallback button, so read a second action for the other button:

```cpp
#include "input_actions.hpp"

// In the bindings file: "aim fallback L" and "aim_alt fallback X".
bool aiming(const sdk::InputActions &input, sdk::InputActions::Handle aim, sdk::InputActions::Handle aim_alt) {
  return input.down(aim) || input.down(aim_alt);
}
```

A controller's trigger goes down when you pull it halfway and comes up when you let it back to a quarter, so it does not flicker in between.

## The bindings file

By convention the file is `assets/input.bindings`. Each line is one row; a line starting with `#` is a comment, and blank lines are ignored.

```text
# action fallback BUTTON: the 32blit button the action reads on every device
jump fallback A
# keyboard rows use SDL key names; repeat a row to add another key
jump keyboard Space
jump keyboard Left Shift
# gamepad rows use SDL controller button names
jump gamepad a
# an action with no fallback button
photo fallback none
photo keyboard P
```

| Row | Meaning |
| --- | --- |
| `action fallback BUTTON` | The 32blit button the action reads on every port, while no keyboard or gamepad row applies. |
| `action fallback none` | Declares the action without a fallback button. |
| `action keyboard Key Name` | A keyboard key, by its SDL scancode name. The name may contain spaces. |
| `action gamepad button` | A controller button, by its SDL name, such as `a`, `b`, `start` or `dpleft`. |

Rules:

- Action names are case-sensitive.
- Fallback buttons are case-sensitive and must be one of `DPAD_LEFT`, `DPAD_RIGHT`, `DPAD_UP`, `DPAD_DOWN`, `A`, `B`, `X`, `Y`, `MENU`, `HOME`, `JOYSTICK`, `L`, `R`, `L2` or `R2`.
- A gamepad row can name the shoulder buttons (`leftshoulder`, `rightshoulder`) but not the triggers. For a trigger, use the fallback button `L2` or `R2` and give that action no keyboard or gamepad rows.
- Key and controller names are not case-sensitive. Key names are physical key positions, so `Z` is the key in that place on any keyboard layout.
- Each action has at most one fallback row. A second fallback row, an unknown button or an unknown key or controller name makes the whole file invalid.

### Fallback rows

A fallback row gives an action its 32blit button. Fallback rows apply on every port, so they also remap the buttons of a handheld device without any code change: change `jump fallback A` to `jump fallback B`, restart, and `jump` reads B.

On the desktop, an action that has keyboard or gamepad rows reads only those, and ignores its fallback button. An action without such rows reads its fallback button, which the desktop port maps to its default keys. Other ports have no keyboard or gamepad rows, so every action reads its fallback button there.

Where an action's fallback comes from, in order:

1. The file's fallback row for that action.
2. A fallback given in code (see below).
3. None: the action is never down unless a keyboard or gamepad row binds it.

## Editing the file in the editor

Open the bindings file from **Project Files**, or create one with **File > New > Input bindings...**. The **Input** panel shows a table with one row per action and the columns **Action**, **Fallback button**, **Keyboard** and **Gamepad**:

- **+ Add action** adds an action. The **...** button next to an action name offers **Rename...** and **Delete action**.
- The **Fallback button** dropdown sets the action's fallback row. The word beside it says whether the value comes from the **file** or from the game's **code**. In the open list, `L`, `R`, `L2` and `R2` show which handhelds have them.
- **+ Key** and **+ Button** wait for you to press a key or a controller button and add it. **Press** replaces an existing binding the same way, and the dropdown lets you pick a name from the list instead.

The panel also lists any problems in the file. Save the file, then restart the game to apply it.

## Reading actions in code

Keep one [[sdk::InputActions]] for the game. Register each action once to get a handle, load the file after `GameScene::open()`, and call `update()` at the start of every game update:

```cpp
#include "game_scene.hpp"
#include "input_actions.hpp"

sdk::GameScene game;
sdk::InputActions input;
sdk::InputActions::Handle jump_action;
sdk::InputActions::Handle menu_action;

void init() {
  blit::set_screen_mode(blit::ScreenMode::hires);
  bool opened = game.open();
  jump_action = input.action("jump");
  menu_action = input.action("menu");
  if (opened) {
    input.load(game.project_asset_path("assets/input.bindings"));
  }
}

void jump() {
  blit::log("jump");
}

void update(uint32_t time) {
  input.update();
  game.update(time);
  if (input.pressed(jump_action)) {
    jump();
  }
}
```

| Call | Returns |
| --- | --- |
| `down(handle)` | `true` while the action is held. With several bindings, it stays held until all of them are released. |
| `pressed(handle)` | `true` in the one update in which the action went down. |
| `released(handle)` | `true` in the one update in which the action went up. |

`action(name)` returns the same handle whether you call it before or after `load()`, and loading a new file never invalidates handles. A missing or invalid file logs one error, makes `load()` return `false`, and leaves the previous bindings in place. `GameScene::project_asset_path()` turns the project-relative path into a file path that works both in the editor and in a shared build.

Input actions do not change [[blit::buttons]]. Code that reads buttons directly keeps working.

## Fallbacks in code

A game that must stay playable even when the file cannot be loaded can also give fallbacks in code:

```cpp
#include "input_actions.hpp"

sdk::InputActions controls;
sdk::InputActions::Handle fire_action;

void register_controls() {
  fire_action = controls.action("fire", blit::Button::A);
}
```

A fallback row in the file still wins over the code fallback.

To let the editor show these actions before the game has run, declare them in a table and register it with `SDK_INPUT_ACTIONS` in a source file that is compiled into the game and passed to `blit_component_metadata` in `CMakeLists.txt`:

```cpp
#include "input_actions.hpp"

const sdk::InputActionInfo game_actions[] = {
  {"jump", blit::Button::A},
  {"pause", blit::Button::MENU},
};
SDK_INPUT_ACTIONS(game_actions);

sdk::InputActions actions;
sdk::InputActions::Handle jump_handle;

void register_actions() {
  jump_handle = actions.action(game_actions[0]);
}
```

The registry exporter then lists each declared action and its code fallback under `actions` in `registry.json`. The **Input** panel shows them next to the file's own actions and marks where each fallback comes from.
