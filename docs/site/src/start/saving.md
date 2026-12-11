---
title: Saving progress
order: 80
summary: Saving and loading game data with SaveRecord, raw progress files, or the engine's save slots.
---

The SDK offers three ways to keep data between runs. All of them write to the game's save folder: on the desktop this is a per-user folder chosen by SDL from the game's author and title (under `%APPDATA%` on Windows); on the 32blit it is on the SD card.

| Use | API | Header |
| --- | --- | --- |
| Named values such as a checkpoint ID or a score | [[sdk::SaveRecord]] with `read_record` and `write_record` | `progress_store.hpp` |
| Your own file format | `sdk::read_progress` and `sdk::write_progress` | `progress_store.hpp` |
| A plain struct in a numbered slot | [[blit::read_save]] and [[blit::write_save]] | `32blit.hpp` |

All of these read or write the whole file at once. Call them at checkpoints or from a menu, not every update.

## Named values with SaveRecord

A `SaveRecord` holds text values under keys, plus a game ID and a version number:

```cpp
#include "progress_store.hpp"

const char save_file[] = "my-game.sav";
const int save_version = 1;

bool save_checkpoint(const char *checkpoint, int coins) {
  sdk::SaveRecord record("my-game", save_version);
  record.set("checkpoint", checkpoint);
  record.set("coins", coins);
  return sdk::write_record(save_file, record);
}

void load_checkpoint() {
  sdk::SaveRecord record("my-game", save_version);
  sdk::ProgressReadResult result = sdk::read_record(save_file, record);
  if (result == sdk::ProgressReadResult::missing) {
    blit::log("no save yet, starting a new game");
    return;
  }
  if (result == sdk::ProgressReadResult::error) {
    return; // read_record has logged the reason
  }
  int coins = 0;
  if (!record.number("coins", coins)) {
    coins = 0;
  }
  blit::log("checkpoint %s, %d coins", std::string(record.text("checkpoint")).c_str(), coins);
}
```

- Keys must not be empty and must not contain `=` or line breaks. Values can be any text, including spaces, quotes and line breaks.
- `set(key, int)` stores a whole number as text; `number(key, value)` reads it back and returns `false` when the key is missing or not a number.
- `read_record` returns `loaded`, `missing` (no save yet) or `error`. A file written by another game ID, by a newer version, or damaged, is an error. On error the reason is logged once.
- After a successful read, `saved_version()` tells you which version wrote the file, so a newer game can convert old saves.
- `write_record` writes a new file and then replaces the old one, so a failed write keeps the previous save. Records are limited to 64 KiB.

### What to save

Save IDs and numbers that mean something in your game, not entity handles or raw positions. Garden Walk saves a checkpoint ID such as `"shed"` and maps it back to a scene and an arrival marker when loading:

```cpp
#include "game_scene.hpp"

sdk::GameScene game;

bool restore_shed_checkpoint() {
  return game.travel("scenes/shed.scene", "player", "from_garden");
}
```

Moving the `from_garden` marker in the editor then changes where the checkpoint restores, without breaking existing saves.

## Raw progress files

`write_progress(filename, payload, error)` stores any bytes. `read_progress(filename, max_bytes, payload, error)` reads them back, refuses files larger than `max_bytes`, and returns the same three results as `read_record`. The filename must be a single file name (no folders), valid on Windows. `error` receives the reason on failure; these two calls do not log.

## Save slots

[[blit::write_save]] and [[blit::read_save]] store a block of bytes, or a plain struct, in a numbered slot (`save0`, `save1`, ...). They work on every port, including the 32blit, without the Game scene library:

```cpp
struct BestScore {
  uint32_t version;
  uint32_t score;
};

BestScore best;

void load_best_score() {
  bool loaded = blit::read_save(best);
  if (!loaded || best.version != 1) {
    best.version = 1;
    best.score = 0;
  }
}

void store_best_score() {
  blit::write_save(best);
}
```

Keep such structs free of pointers and include a version field, because the bytes are written exactly as they are in memory.
