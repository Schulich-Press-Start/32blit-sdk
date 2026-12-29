---
title: The enemy
order: 40
summary: Name the collision categories, make slime and coin prefabs, and write the code that slides slimes across the arena and removes them when they leave.
---

Slimes appear at the edges of the arena and slide across it in a straight line. The game creates many of them while it runs, so instead of placing them in the scene you describe one slime as a **prefab**, a template the code copies. The coin the player collects is a prefab too.

## Name the collision categories

Every `BoxCollider2D` has a **category**, a number from 0 to 31. The game asks questions such as "which Enemy or Coin boxes does the player touch?", so give the numbers names:

1. Choose **File > Collision Categories...**.
2. Click **Add Category** and type `Player`. Do the same for `Enemy` and `Coin`, so the rows read 0 Player, 1 Enemy, 2 Coin.
3. Click **Save**. The editor writes the names to `blit-project.json` as `"collision_categories": ["Player", "Enemy", "Coin"]`.

![The Collision Categories dialog with Player, Enemy and Coin](../../images/start/first-game/collision-categories.png)

Player is category 0 (the default, which the player already has), Enemy is 1 and Coin is 2. In the inspector, **category** now offers these names. A category on its own does nothing: the code decides which categories to test, with a **mask**.

Every `BoxCollider2D` also has a **mask** field: one checkbox per category, ticking the categories that box detects. All are ticked by default. This game passes its mask in code (see [React to touches](main-game.md#react-to-touches)), so leave **mask** as it is.

## Import the slime and coin sprites

Do as you did for the player, in **Sprites**:

| PNG | Sprite | Frame size | Clip | Cells | Duration |
| --- | --- | --- | --- | --- | --- |
| `assets/slime.png` | `assets/sprite/slime` | 16 x 16 | `wobble` | 0, 1 | 250 ms |
| `assets/coin.png` | `assets/sprite/coin` | 16 x 16 | `spin` | 0, 1, 2, 3 | 120 ms |

Save each sprite with <kbd>Ctrl</kbd>+<kbd>S</kbd>.

## Make the slime prefab

1. Open **Prefabs** (right dock **+** > **Prefabs**) with `main.scene` open.
2. Click **Add prefab...**, type `slime` and click **Create**.
3. Choose **Add Component > Sprite**. In the dialog, tick **asset** and choose `assets/sprite/slime`, tick **offset_x** and **offset_y** and set both to `-8`, then click **Add**.

![Adding a Sprite to the slime prefab: ticked fields get the prefab's own values](../../images/start/first-game/slime-prefab-sprite.png)

4. Choose **Add Component > BoxCollider2D** and click **Add**. In the inspector, set **category** to **Enemy**, `offset_x` to `-6`, `offset_y` to `-3`, `width` to `12` and `height` to `10`.

![The slime prefab's BoxCollider2D: category Enemy, and the mask with every category ticked, as it is by default](../../images/start/first-game/slime-prefab-collider.png)

The box covers the slime's body, not the empty space above it. A prefab needs no `Transform2D`: the code gives each copy its position when it creates it.

## Make the coin prefab

Click **Add prefab...** again and create `coin` the same way:

- `Sprite`: **asset** `assets/sprite/coin`, `offset_x` and `offset_y` `-8`.
- `BoxCollider2D`: **category** **Coin**, `offset_x` `-5`, `offset_y` `-6`, `width` `10`, `height` `12`.

Save the scene. `scenes/main.scene` now reads:

```text
scene 1 main
entity player
  Transform2D x=160 y=120
  Sprite asset=assets/sprite/player offset_x=-8 offset_y=-8
  BoxCollider2D height=10 offset_x=-5 offset_y=-5 width=10
prefab slime
  Sprite asset=assets/sprite/slime offset_x=-8 offset_y=-8
  BoxCollider2D category=1 height=10 offset_x=-6 offset_y=-3 width=12
prefab coin
  Sprite asset=assets/sprite/coin offset_x=-8 offset_y=-8
  BoxCollider2D category=2 height=12 offset_x=-5 offset_y=-6 width=10
```

A prefab is not in the game until code creates a copy of it. Its sprite is loaded with the scene, so creating a copy later is quick.

## Write the slime code

Each slime needs to remember which way it slides. Add these lines at the end of the variables at the top of `game.cpp`:

```cpp chain=first-game
// The category numbers from collision_categories in blit-project.json.
const uint32_t enemy_category = 1;
const uint32_t coin_category = 2;

// One slime in the arena and how fast it slides, in pixels per second.
struct Slime {
  sdk::Entity entity;
  blit::Vec2 velocity;
};

// The slimes alive now: the first slime_count entries of the array.
const int max_slimes = 40;
Slime slimes[max_slimes];
int slime_count = 0;
```

An `sdk::Entity` is a handle to one entity in `game.world`. The array has room for 40 slimes; only the first `slime_count` are in use.

Add this function above `init()`:

```cpp chain=first-game
// Destroy slime number index and move the last slime into its place.
void remove_slime(int index) {
  game.world.destroy(slimes[index].entity);
  slime_count = slime_count - 1;
  slimes[index] = slimes[slime_count];
}
```

`destroy` removes the entity and all its components from the world. Copying the last slime into the gap keeps the used part of the array without holes.

Add this one below it:

```cpp chain=first-game
// True when a position is more than one tile outside the arena.
bool is_outside_arena(const sdk::Transform2D &position) {
  blit::Size size = game.map_size();
  float margin = 16.0f;
  if(position.x < -margin || position.y < -margin) {
    return true;
  }
  if(position.x > size.w + margin || position.y > size.h + margin) {
    return true;
  }
  return false;
}
```

`map_size()` is the size of the map in pixels, 320 x 240 here. Slimes start just outside it, so the test allows a margin of one tile.

Then add the function that moves the slimes:

```cpp chain=first-game
// Slide every slime along its velocity and remove the ones that have left the arena.
void move_slimes() {
  for(int i = slime_count - 1; i >= 0; i--) {
    sdk::Transform2D *position = game.world.get<sdk::Transform2D>(slimes[i].entity);
    position->x = position->x + slimes[i].velocity.x * seconds_per_update;
    position->y = position->y + slimes[i].velocity.y * seconds_per_update;
    if(is_outside_arena(*position)) {
      remove_slime(i);
    }
  }
}
```

The loop counts down, so removing slime `i` (which moves the last slime into place `i`) never skips a slime that still has to move. Slimes move by changing their `Transform2D` directly: they pass over the walls, which only stop the player.

And one more, to clear the arena when a game ends:

```cpp chain=first-game
// Destroy every slime.
void remove_all_slimes() {
  for(int i = slime_count - 1; i >= 0; i--) {
    remove_slime(i);
  }
}
```

There is nothing to see yet: no code creates slimes. That is the job of the [main game scene](main-game.md).
