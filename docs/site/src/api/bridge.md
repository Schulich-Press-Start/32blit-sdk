---
title: Debug bridge
order: 90
summary: Inspecting and driving a running desktop game from the blit console, blit dev and the editor.
---

The debug bridge lets tools talk to a running desktop game. Through it you can list entities, read and change component values, pause the game and step it one update at a time, hold buttons from a script, and save and restore the game's World. The `blit console` and `blit dev` commands and the editor's **Live** panel all use it.

The bridge exists only in native desktop (SDL) **Debug** builds. It is not linked into Release, handheld or browser builds, so it costs nothing in a shipped game.

## Turning it on

1. Configure the game as Debug. The CMake option `BLIT_DEV_BRIDGE` is on by default; set it to `OFF` to leave the bridge out of Debug builds too. Debug builds then define the `BLIT_DEV_BRIDGE` macro.
2. If the game keeps its state in an `sdk::World`, attach it from `init()` with [[sdk::bridge_attach]], after the World and its pools are set up. Pass the `SceneRuntime` as well if you have one: it enables `spawn` and `load_scene` and lets `blit dev` restore the scene after a rebuild. A `GameScene` game attaches its World and scenes for you.
3. Start the game with `--bridge 127.0.0.1:PORT`. Without that option the bridge stays off, even in a Debug build.

Guard the include and the call, because Release builds do not have the bridge:

```cpp
#include "world.hpp"
#ifdef BLIT_DEV_BRIDGE
#include "bridge.hpp"
#endif

sdk::World world(256);

void init() {
  // Register pools and create entities first.
#ifdef BLIT_DEV_BRIDGE
  sdk::bridge_attach(world);
#endif
}
```

Without an attached World the bridge still answers `hello` and `stats`, pauses, steps and resumes the game, overrides buttons and forwards the game's log lines. Reading or changing entities needs a World.

## blit console

Install the desktop tools once (Python 3.9 or newer):

```text
python -m pip install -e tools/blit-tools
```

Run the game with a bridge address, then connect a console to it. Both default to port 6132:

```text
./build/my-game --bridge 127.0.0.1:6132
blit console
```

`blit console` with no options opens a `blit>` prompt; type `quit` or `exit` to leave. To run commands without a prompt, repeat `--exec`, read them from a file with `--script FILE` (`-` reads standard input), or print a value every time it changes with `--watch ENTITY.COMPONENT.FIELD`. `--json` prints one JSON reply per command, for scripts. `--connect 127.0.0.1:PORT` chooses another address.

```text
blit console --exec "set player.Transform2D.x 200" --exec "get player.Transform2D" --json
```

| Command | What it does |
| --- | --- |
| `hello` | Game title, screen size and format, and whether a World is attached |
| `list` | Named entities |
| `components` | Registered components and their fields |
| `get ENTITY.COMPONENT` or `get ENTITY.COMPONENT.FIELD` | Read values without changing them |
| `set ENTITY.COMPONENT.FIELD VALUE` | Change one field |
| `add ENTITY.COMPONENT`, `remove ENTITY.COMPONENT` | Add or remove a component |
| `destroy ENTITY` | Destroy an entity |
| `spawn PREFAB X Y` | Create an entity from a prefab (needs a SceneRuntime) |
| `load_scene PATH` | Replace the scene (needs a SceneRuntime) |
| `snapshot` | Save the World (or scene) as text |
| `pause`, `step`, `resume` | Stop updates, run one 10 ms update while paused, run normally again |
| `stats` | Time of the last update and render in microseconds |

`stats` also reports `live_bytes` and `peak_bytes` when the game is built with a memory cap such as `-DBLIT_MEMORY_CAP_MB=64`. These count the game's C++ allocations only, not the whole process.

## blit dev

`blit dev` builds the game, starts it with a bridge, and restarts it when you rebuild. Before each restart it takes a snapshot and restores it after `init()` in the new process, so the game continues from where it was. Only World state is restored: globals, timers and audio start again.

```text
blit dev --build-dir build --target my-game --exe build/my-game --build-on-save --scene levels/level1.scene
```

- `--build-on-save` rebuilds when project files change. Without it, `blit dev` waits for the executable to change, so you can build from your IDE.
- `--scene PATH` reloads that scene in the running game when you save it, without rebuilding. An invalid scene file reports `file:line` and keeps the current scene. `--scene-watch PATH` adds files the scene includes.
- `--panel WxH` starts the game with that emulated panel, for a screen larger than the default 480x272.
- A failed build leaves the running game alone.

The editor's **Live Run** button runs `blit dev` for the open project.

## In the editor

[Logs, console and live editing](../editor/logs-and-console.md) describes these panels in full.

**Run** and **Live Run** connect the editor to the game automatically. To connect to a game you started yourself, choose **File > Attach to Running Game...** and enter its bridge address. Then:

- The **Live** panel lists the game's named entities. Select one, pick a component, change a field and click **Apply**. Live edits change only the running game, not the project files.
- The **Game** menu has **Refresh entities** (<kbd>F5</kbd>), **Pause**, **Step 10 ms**, **Resume** and **Disconnect**.
- The **Tools** panel's **Console** accepts the same commands as `blit console`.

## Scripted input

The bridge can hold buttons for the game, which is useful for automated tests and for headless machines. The protocol is one JSON object per line over TCP on `127.0.0.1`. Send each request with a new `id` and wait for its reply before sending the next:

```json
{"id":1,"pause":1}
{"id":2,"buttons":16}
{"id":3,"step":1}
{"id":4,"buttons":null}
{"id":5,"resume":1}
```

`buttons` is a bit mask: left 1, right 2, up 4, down 8, A 16, B 32, X 64, Y 128, menu 256, home 512, joystick click 1024. Add values to hold several buttons. The mask replaces the real buttons until you send `null`. Each `step` runs one update, so the game sees a press on the first step after the mask changes.

## Protocol limits

- Only the loopback address `127.0.0.1` is accepted, and at most two tools can connect at once.
- Frames are UTF-8 JSON Lines of at most 1 MiB, including the line feed.
- The game handles at most one request per update.
- Log lines are sent on a best-effort basis: a busy client can miss some.

The engine side of the bridge is the `sdk::dev_bridge` namespace in `bridge.hpp`. The desktop runtime calls those functions; games only call [[sdk::bridge_attach]].
