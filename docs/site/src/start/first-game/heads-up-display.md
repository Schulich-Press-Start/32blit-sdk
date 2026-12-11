---
title: Heads up display
order: 60
summary: Make a menu layout with a Play button, show it at the start and after a game over, and draw the score on the screen.
---

The game works, but it starts at once, ends silently and cannot be restarted. In this part you add a **heads up display** (HUD): the number of coins at the top of the screen, a menu with a **Play** button, and a game over message.

## Make the menu layout

1. Choose **File > New > UI layout...**, keep the name `menu` in `assets/ui` and click **Create**. The empty 320 x 240 layout opens in **UI**.
2. Click **Add Widget** and choose **Panel**. Set **ID** to `box`, **Position** to 70, 60 and **Size** to 180, 120.
3. Add a **Label**. Set **ID** to `title`, **Position** to 80, 72, **Size** to 160, 16 and **Text** to `SLIME DODGE`.
4. Add another **Label**: **ID** `hint`, **Position** 80, 96, **Size** 160, 30, **Text** `Grab the coins. Dodge the slimes.`, and tick **Wrap text**.
5. Add a **Button**: **ID** `play`, **Position** 110, 136, **Size** 100, 24, **Text** `Play`. Tick **Initial focus**.
6. Click **Save** above the canvas (**File > Save UI Layout**).

![The menu layout: a panel with the title, the hint and the Play button](../../images/start/first-game/menu-layout.png)

The game never reads the labels. It only needs the button's ID, `play`, which it receives when the player activates the button.

## Show the menu in the scene

1. Click the `main.scene` tab. In **Entities**, click **Add entity...**, type `menu` and click **Create**.
2. Choose **Add Component > ScreenUi**. Set **asset** to `assets/ui/menu.ui.json` and **dim** to `96`, and tick **modal**. Leave **visible** ticked.
3. Save the scene.

![The menu entity with its ScreenUi component](../../images/start/first-game/menu-entity.png)

A `ScreenUi` draws a layout over the game. **dim** darkens the arena behind it. **modal** means that while the layout is visible it takes the D-pad and the A button (<kbd>Z</kbd> on a PC; a mouse click works too) and `game.update()` reports the game as paused. Because **visible** is ticked, the menu shows as soon as the game starts.

## Write the HUD code

Add one variable at the end of the variables:

```cpp chain=first-game
// True after a round has ended, to show GAME OVER.
bool round_over = false;
```

Add this function above `collect_coin()`:

```cpp chain=first-game
// Show or hide the menu layout of the menu entity.
void show_menu(bool visible) {
  sdk::ScreenUi *menu = game.world.get<sdk::ScreenUi>(game.world.find("menu"));
  menu->visible = visible;
}
```

`visible` is the same field as the checkbox in the inspector.

Replace `game_over()` so that it brings the menu back:

```cpp chain=first-game
// A slime touched the player: stop the round and show the menu.
void game_over() {
  playing = false;
  round_over = true;
  remove_all_slimes();
  show_menu(true);
}
```

Add this function above `init()`. It runs when the **Play** button is activated:

```cpp chain=first-game
// The Play button was pressed: hide the menu and start a round.
void on_play_pressed() {
  show_menu(false);
  round_over = false;
  new_game();
}
```

The HUD writes the score into text with `std::snprintf`, from the standard header `<cstdio>`. Add it below the other `#include` lines at the top of `game.cpp`:

```cpp chain=first-game
#include <cstdio>
```

Then add the function that draws the HUD, also above `init()`:

```cpp chain=first-game
// Draw the coin count at the top of the screen, and GAME OVER above the menu after a round.
void draw_hud() {
  char text[32];
  blit::screen.pen = blit::Pen(0, 0, 0, 160);
  blit::screen.rectangle(blit::Rect(0, 0, 320, 14));
  blit::screen.pen = blit::Pen(255, 255, 255);
  std::snprintf(text, sizeof(text), "Coins: %d", score);
  blit::screen.text(text, blit::minimal_font, blit::Point(6, 4));
  if(round_over) {
    blit::screen.pen = blit::Pen(255, 96, 96);
    blit::screen.text("GAME OVER", blit::outline_font, blit::Point(160, 44), true, blit::TextAlign::center_center);
  }
}
```

The first two lines after `text` draw a half-transparent black bar (the fourth `Pen` value is the opacity), so the white text stays readable over the stone wall. `std::snprintf` writes `Coins: ` and the score into the 32-character `text` array, which lives on the stack, so drawing the HUD allocates no memory each frame. `blit::screen.text` draws text in screen pixels; the score is drawn by code because the labels of a UI layout are fixed text.

Replace `init()`. It no longer starts a round, because the menu does that now:

```cpp chain=first-game
// Choose the screen size, load the scene and set up the controls. The menu starts the first round.
void init() {
  blit::set_screen_mode(blit::ScreenMode::hires, blit::Size(320, 240));
  ready = game.open();
  if(ready) {
    register_actions();
  }
}
```

Replace `update()` so that it reacts to the button:

```cpp chain=first-game
// Called 100 times a second: handle the menu, then run the round.
void update(uint32_t time) {
  game_time = time;
  input.update();
  sdk::GameSceneUpdate frame = game.update(time);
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

`game.update()` passes the buttons to the visible menu. When the player activates a button, `frame.activated` holds its ID. While the menu is visible, `frame.paused` is `true`, so nothing moves behind it.

Finally, replace `render()` so that it draws the menu and the HUD over the arena:

```cpp chain=first-game
// Draw the arena and the sprites, then the menu, then the HUD on top.
void render(uint32_t time) {
  blit::screen.pen = blit::Pen(0, 0, 0);
  blit::screen.clear();
  game.draw(time);
  game.draw_ui();
  draw_hud();
}
```

`draw_ui()` draws every visible `ScreenUi` layout, here the menu.

## Play

Save, click **Build & Run**, and press <kbd>Z</kbd> or click **Play**. Collect a few coins, let a slime catch you, read the GAME OVER message and press **Play** again: the score goes back to 0 and a new round starts.

![The menu at the start, a round, GAME OVER, and a new round after pressing Play](../../images/start/first-game/game-over-restart.gif)

Next: [finishing up](finishing-up.md).
