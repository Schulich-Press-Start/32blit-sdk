---
title: Logging
order: 90
summary: Writing log lines with blit::log and its Info, Warning and Error levels, and where to read them.
---

[[blit::log]] writes one line to the game log. It works like `printf` and adds the newline itself:

```cpp
void report_score(int score) {
  blit::log("score %d", score);
}
```

## Levels

Pass a [[blit::LogLevel]] first to mark a line as a warning or an error:

| Level | Prefix | Colour in the editor's Build / Game Log |
| --- | --- | --- |
| `blit::LogLevel::Info` (the default) | none | Normal text |
| `blit::LogLevel::Warning` | `WARNING: ` | Yellow |
| `blit::LogLevel::Error` | `ERROR: ` | Red |

```cpp
void check_health(int health) {
  if (health <= 0) {
    blit::log(blit::LogLevel::Error, "health is %d, the player should be dead", health);
  } else if (health < 10) {
    blit::log(blit::LogLevel::Warning, "low health %d", health);
  } else {
    blit::log(blit::LogLevel::Info, "health %d", health);
  }
}
```

The editor picks the colour from the prefix, so a line you print yourself that starts with `WARNING: ` or `ERROR: ` is coloured the same way.

## Length

A line keeps at most 254 characters, counting the prefix. Longer messages are cut short. `blit::log` formats into a fixed buffer, so it never allocates memory.

## Where the lines go

| Target | Output |
| --- | --- |
| Desktop SDL build (Windows, Linux, macOS) | Standard output of the game process. The game makes standard output unbuffered before `init()`, so lines appear immediately. |
| Started from the editor | **Tools > Build / Game Log**, together with the CMake and compiler output. |
| 32blit handheld | The USB serial connection. |

When the editor is connected to a running game through the debug bridge, the game's log lines are also sent over the bridge.

## SDK messages

The SDK uses the same function for its own messages. For example, a scene that fails to load logs one `ERROR:` line in the form `file:line: message`, and loaders such as `UiScreen::load` or `InputActions::load` log one error with the reason when a file cannot be used. Check the log first when something does not appear in the game.

## Logging in update

`update()` runs 100 times a second. Logging from every update floods the log and slows the game. Log events (a level starting, a door entered, a load failing) rather than state that changes every update.
