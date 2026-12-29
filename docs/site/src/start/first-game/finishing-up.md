---
title: Finishing up
order: 70
summary: Play sound effects, add a sparkle where a coin is collected, save the best score between runs, and ideas for taking the game further.
---

The game is complete. In this last part you give it sound, make a coin burst into sparkles when the player collects it, and make the game remember the best score, even after you close it.

## Make an audio cue file

An audio cue file gives each WAV a short name, a **cue**, that the code plays.

1. Choose **File > New > Audio cue file...**, keep the name `cues` in `assets/audio` and click **Create**. The file opens in **Audio**.
2. Type `coin` in **Cue ID**, choose `assets/coin.wav` in **WAV** and click **Add Cue**.
3. Click **New Cue**, type `hit`, choose `assets/hit.wav` and click **Add Cue**.
4. Click **Save**.

![The audio cue file with the coin and hit cues](../../images/start/first-game/audio-cues.png)

**Play Preview** plays the chosen WAV, so you can check each cue in the editor.

## Make the coin sparkle

A visual effect (`.vfx.json`) is a short burst of particles. The sparkle is about 20 small yellow discs that fly out from one point and fade.

1. Choose **File > New > VFX / particles...**, type `sparkle` as the **Name**, keep the path `assets/vfx` and click **Create**. The effect opens in **VFX**.
2. Type `Sparkle` in **Effect name** and click **Apply name**. Keep **Duration (ms)** at `600`.
3. Open the **Add layer** dropdown and choose **Discs (no sprite)**. Keep **Disc 1** as it is.
4. In **1. Spawn**, set **Burst count** to `20`, **Lifetime min / max (ms)** to `300` and `600`, **Speed min / max (px/s)** to `40` and `90`, and **Initial scale min / max** to `2` and `3` (set the maximum first). Leave **Rate** at `0`, so all the particles appear at once, and **Direction** at 0 to 6.28 radians, so they fly out in every direction.
5. In **2. Motion / forces**, set **Drag per second** to `3`, so the particles slow down.
6. In **3. Over lifetime**, set **End scale multiplier** to `0.3`. Click the **Birth color / alpha** swatch, enter `#FFF08CFF` and click **Apply**; click the **End color / alpha** swatch, enter `#FFA02800` and click **Apply**. The particles start pale yellow and fade to transparent orange.
7. Click **Play effect** to watch it, then click **Save**.

![The Spawn section of the sparkle effect](../../images/start/first-game/sparkle-spawn.png)

[Make and place a particle effect](../../editor/tutorials/particle-effect.md) and [Effects and particles](../../editor/vfx.md) explain every field.

## Play the sounds and the sparkle

Add three headers below the other `#include` lines:

```cpp chain=first-game
#include "audio_cues.hpp"
#include "progress_store.hpp"
#include "vfx.hpp"
```

Add these variables at the end of the variables:

```cpp chain=first-game
// The sound effects from assets/audio/cues.audio.json.
sdk::AudioCues sounds;
bool sounds_ready = false;

// The coin sparkle from assets/vfx/sparkle.vfx.json.
sdk::Vfx sparkle;
bool sparkle_ready = false;

// The best score, and the file that keeps it between runs.
sdk::SaveRecord save_record("slime-dodge", 1);
const char save_file[] = "slime-dodge.sav";
int best_score = 0;
```

An `sdk::Vfx` plays one effect at a time, anywhere on the map. It is not an entity: the code starts it, advances it and draws it.

Add these two functions above `collect_coin()`:

```cpp chain=first-game
// Play a cue from the audio cue file, if the file loaded.
void play_sound(const char *cue) {
  if(sounds_ready) {
    sounds.play(cue);
  }
}

// Start the sparkle at a point on the map, if the effect loaded.
void show_sparkle(blit::Point where) {
  if(sparkle_ready) {
    sparkle.start(game_time, where, blit::random());
  }
}
```

`start` restarts the effect at `where`, using the same game clock as the slime timer. The last value is the random seed: a different seed each time gives each sparkle a different pattern.

Replace `collect_coin()` so that it plays the coin sound and the sparkle where the coin was:

```cpp chain=first-game
// The player picked up the coin: sparkle, play a sound, score a point and place a new coin.
void collect_coin() {
  sdk::Transform2D *place = game.world.get<sdk::Transform2D>(coin);
  show_sparkle(blit::Point(static_cast<int>(place->x), static_cast<int>(place->y)));
  play_sound("coin");
  game.world.destroy(coin);
  score = score + 1;
  spawn_coin();
}
```

The coin's position is read before the coin is destroyed.

## Save the high score

A `sdk::SaveRecord` is a set of named values that the SDK writes to the game's save folder: a per-user folder on a PC, the SD card on a 32blit. The name `"slime-dodge"` marks the file as this game's, and `1` is the version of its contents.

Add these two functions above `collect_coin()`:

```cpp chain=first-game
// Read the best score from the save file, if there is one.
void load_best_score() {
  if(sdk::read_record(save_file, save_record) == sdk::ProgressReadResult::loaded) {
    save_record.number("best", best_score);
  }
}

// Write the best score to the save file.
void save_best_score() {
  save_record.set("best", best_score);
  sdk::write_record(save_file, save_record);
}
```

`read_record` returns `missing` the first time, when no file exists yet, and then `best_score` stays 0. `number("best", ...)` copies the stored value into `best_score`.

Replace `game_over()` so that it plays the hit sound and keeps a new best score:

```cpp chain=first-game
// A slime touched the player: play a sound, keep a new best score and show the menu.
void game_over() {
  playing = false;
  round_over = true;
  play_sound("hit");
  if(score > best_score) {
    best_score = score;
    save_best_score();
  }
  remove_all_slimes();
  show_menu(true);
}
```

Replace `draw_hud()` so that it also shows the best score, in the top-right corner:

```cpp chain=first-game
// Draw the coin count and the best score at the top, and GAME OVER above the menu after a round.
void draw_hud() {
  char text[32];
  blit::screen.pen = blit::Pen(0, 0, 0, 160);
  blit::screen.rectangle(blit::Rect(0, 0, 320, 14));
  blit::screen.pen = blit::Pen(255, 255, 255);
  std::snprintf(text, sizeof(text), "Coins: %d", score);
  blit::screen.text(text, blit::minimal_font, blit::Point(6, 4));
  std::snprintf(text, sizeof(text), "Best: %d", best_score);
  blit::screen.text(text, blit::minimal_font, blit::Point(314, 4), true, blit::TextAlign::top_right);
  if(round_over) {
    blit::screen.pen = blit::Pen(255, 96, 96);
    blit::screen.text("GAME OVER", blit::outline_font, blit::Point(160, 44), true, blit::TextAlign::center_center);
  }
}
```

Replace `init()` so that it loads the sounds, the sparkle and the best score at startup:

```cpp chain=first-game
// Choose the screen size, load the scene, the controls, the sounds, the sparkle and the best score.
void init() {
  blit::set_screen_mode(blit::ScreenMode::hires, blit::Size(320, 240));
  ready = game.open();
  if(ready) {
    register_actions();
    sounds_ready = sounds.load("assets/audio/cues.audio.json", game);
    sparkle_ready = sparkle.load("assets/vfx/sparkle.vfx.json", game);
    load_best_score();
  }
}
```

`sounds.load` and `sparkle.load` must come after `game.open()`, because they find their files through the open project. If a file is missing, `load` logs why and returns `false`, and `play_sound` or `show_sparkle` then does nothing.

Replace `update()` so that the sparkle moves on every update:

```cpp chain=first-game
// Called 100 times a second: advance the sparkle, handle the menu, then run the round.
void update(uint32_t time) {
  game_time = time;
  input.update();
  sdk::GameSceneUpdate frame = game.update(time);
  sparkle.update(game_time);
  if(frame.activated == "play") {
    on_play_pressed();
  }
  if(!ready || frame.paused || !playing) {
    return;
  }
  move_player();
  move_slimes();
  spawn_slimes_over_time();
  check_touches();
}
```

Last, replace `render()` so that it draws the sparkle over the sprites and under the menu:

```cpp chain=first-game
// Draw the arena and the sprites, then the sparkle, the menu and the HUD on top.
void render(uint32_t time) {
  blit::screen.pen = blit::Pen(0, 0, 0);
  blit::screen.clear();
  game.draw(time);
  sparkle.draw(blit::screen);
  game.draw_ui();
  draw_hud();
}
```

`sparkle.draw` draws the particles as they were at the last `sparkle.update`. Its second value is the map pixel at the top-left of the screen; the arena has no camera, so the default (0, 0) is right.

## Play

Save, click **Build & Run** and play a few rounds. A coin bursts into sparkles and chimes, a slime thuds, and **Best** keeps the highest score. Close the game, click **Build & Run** again: **Best** still shows your record.

![After closing and starting the game again, Best still shows 4](../../images/start/first-game/best-after-relaunch.png)

![The player collects coins: each coin bursts into yellow sparkles where it was, and the coin count goes up](../../images/start/first-game/coin-sparkle.gif)

Your game is finished. Compare it with `examples/first-game` in the SDK if something does not work.

## Where to go next

Some ideas to try on your own:

- Make the game harder over time: lower `slime_interval_ms` a little each time a coin is collected.
- Add a second enemy prefab with its own sprite and speed, and pick one of the two in `spawn_slime()`.
- Use a bigger map and a `Camera2D` that follows the player, as in [Top-down scene from scratch](../../editor/tutorials/top-down-scene.md).
- Make a second, red effect and play it where a slime catches the player.

To learn more about what you used here:

- [Input actions](../input-actions.md) and [Saving](../saving.md) describe the bindings file and save records in full.
- [Entities, prefabs and the inspector](../../editor/entities.md) and [UI layouts](../../editor/ui-layouts.md) describe the editor panels.
- [World and scenes](../../api/world.md) and [Game scene](../../api/game_scene.md) list everything the game code can call.
