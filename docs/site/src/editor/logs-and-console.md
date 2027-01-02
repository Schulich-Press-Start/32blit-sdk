---
title: Logs, console and live editing
nav_title: Logs and console
order: 160
group: Running games
summary: Read build and game output with coloured blit::log levels, send console commands to a running game, inspect and change live values, and attach to a game you started yourself.
---

The **Tools** panel in the bottom dock has two views, chosen with the dropdown at its top: **Build / Game Log** and **Console**. The **Live** panel in the right dock shows the running game's entities. Open either panel from the **+** button of a dock if it is not already open (see [Docks and panels](interface.md#docks-and-panels)).

## Build / Game Log

The log shows the output of the current launch: CMake configure and build messages, then everything the game prints. It is cleared each time you start **Preview**, **Run**, **Live Run**, **Play** or **Reconfigure**, and keeps the most recent 32 KB.

<!-- shot: editor/console/game-log.png | Tools > Build / Game Log with a white, a yellow WARNING and a red ERROR line from blit::log, and Show first error; a copy of examples/garden-walk in a folder without a user name in its path, started with Run -->

- While you are scrolled to the bottom, the log follows new output. Scroll up to read earlier lines without the view jumping; scroll back to the bottom to follow again.
- When a build or the game fails, **Tools** opens the log at the first error. **Show first error** jumps there again.
- Select text with the mouse and copy it with <kbd>Ctrl</kbd>+<kbd>C</kbd>. The log is read-only.
- Desktop games print as they run; you do not need to flush output.

### Log levels and colours

Write log lines from game code with `blit::log`. It works like `printf`, adds the newline itself and works on every target, including the handheld:

```cpp
void report_round(int round, int lives) {
  blit::log("Round %d started", round);
  if(lives == 1) {
    blit::log(blit::LogLevel::Warning, "Last life in round %d", round);
  }
}

void report_missing_file(const char *path) {
  blit::log(blit::LogLevel::Error, "Could not open %s", path);
}
```

The level adds a prefix, and the log colours each line by its prefix:

| Call | Line starts with | Colour in the log |
| --- | --- | --- |
| `blit::log(...)` | (nothing) | Normal text |
| `blit::log(blit::LogLevel::Warning, ...)` | `WARNING: ` | Yellow (dark brown in the light theme) |
| `blit::log(blit::LogLevel::Error, ...)` | `ERROR: ` | Red |

Any line that starts with exactly `WARNING: ` or `ERROR: ` (capital letters and a space) is coloured, including lines from `printf`. Compiler, linker and CMake errors and warnings are coloured too. A log line keeps at most 254 characters including the prefix; longer messages are cut short. See [Logging](../start/logging.md) for more about logging in games.

## Live

When the editor is connected to a game that uses a `World`, **Live** shows its entities. The panel is marked **Temporary changes only**: nothing you change here is saved to your files.

1. Choose an entity in the dropdown. **Game > Refresh entities** (<kbd>F5</kbd>) reloads the list.
2. Choose a **Component**.
3. Each field shows its name and type. Edit a value and click **Apply** (or press <kbd>Enter</kbd>). Until it is applied, the old value is shown as **Current:**.

![The Live panel editing a field of a running game](../images/editor/console/live-panel.png)

Fields of type `bool`, `int32`, `uint32`, `float`, `string` and `path` can be edited; other fields, such as entity references, are shown as **(read-only)**. Only entities with a name can be read, and an entity whose name contains a space or a dot is read-only. Values must be a single line without leading or trailing spaces.

Without a connection, Live says **Play or attach to a running game with a World to inspect live entities.**

## Console

**Tools > Console** sends one command at a time to the running game. Type a command and press <kbd>Enter</kbd> or click **Send**. The game's reply or error appears below the box. The console is available while the editor is connected to a game with a `World`.

![The Console view after a set command](../images/editor/console/console.png)

| Command | Example | Effect |
| --- | --- | --- |
| `set entity.Component.field value` | `set player.Transform2D.x 40` | Sets one field. |
| `add entity.Component` | `add crate.BoxCollider2D` | Adds a component with its default values. |
| `remove entity.Component` | `remove crate.BoxCollider2D` | Removes a component. |
| `destroy entity` | `destroy crate` | Destroys an entity. |
| `spawn prefab x y` | `spawn crate 120 80` | Creates an instance of a prefab at a 2D position. |
| `load_scene path` | `load_scene scenes/shed.scene` | Replaces the running scene with a saved scene. |

Entities are found by their `Name`. `spawn` and `load_scene` need a game that runs scenes (a scene game or the generic player). Like Live, console commands change only the running game.

## The debug bridge

The editor talks to a game through the game's debug bridge: a connection on the local computer (`127.0.0.1`) only. **Preview**, **Run** and **Live Run** start the game with a bridge on `127.0.0.1:8765` and connect automatically. **Play** does not use the bridge.

The status at the right of the menu bar shows **Connecting...**, then **Connected to** and the game's title, with **(no World)** when the game has no `World` to inspect. **Game > Disconnect** closes the connection and leaves the game running.

### Attach to a game you started

To connect to a Debug game you started yourself (for example from your IDE):

1. Start the game with a bridge address: `game.exe --bridge 127.0.0.1:8765`. Games started by `blit dev` have one too.
2. In the editor choose **File > Attach to Running Game...**.
3. Enter the address and click **Attach** (or press <kbd>Enter</kbd>).

![The Attach to Running Game dialog](../images/editor/console/attach-dialog.png)

The port must be from 1 to 65535. If the connection fails, the dialog shows why. To connect at startup without opening a project, start the editor with `--connect 127.0.0.1:8765`; with `--project`, `--connect` only chooses the address the editor uses for its own launches.
