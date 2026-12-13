# Particle gallery

The four effects of the official 32blit particle example (smoke, sparks, bouncing rain and basic rain), rebuilt with the SDK's effects system. Every effect is an ordinary `.vfx.json` asset placed in `scenes/main.scene`, so you can open, tweak and preview it in the editor without touching C++.

| File | What it is |
| --- | --- |
| `scenes/main.scene` | One 320×240 scene: a `ParticleEmitter2D` entity per effect, `Sprite` entities for the floor and the raised block, and a `ScreenUi` for the labels |
| `assets/vfx/*.vfx.json` | The four effect recipes |
| `assets/sprite/` | The floor and raised-block art |
| `assets/ui/labels.ui.json` | Title bar and effect labels |
| `game.cpp` | Opens the scene; **A** restarts every effect, **B** shows one effect at a time |

## Tweaking an effect in the editor

Open the project with `32blit-editor --project examples/particle-gallery` (or **File → Open project**). The scene opens in the 2D viewport with all four emitters playing (**View options… → Play effects** turns that off); pick one in **Entities** to see its `ParticleEmitter2D` (asset, seed, emitting). Open its asset from the project files to edit it in the **VFX** tab, which starts playing it straight away. Each recipe is grouped as *1. Spawn*, *2. Motion / forces*, *3. Over lifetime* and *4. Streak*.

Like the original, which draws with `screen.circle` and `screen.pixel`, every effect is a *Discs (no sprite)* layer: each particle draws flat filled circles whose radius is the particle's scale in pixels (scale 0 draws a single pixel). This is the cheapest particle draw on handhelds; a sprite layer costs several times more per pixel.

- **Smoke** (`smoke.vfx.json`): 60 puffs a second with an *Extra velocity* box of ±10 px/s sideways and 41–60 px/s upward. *Wind* (amplitude 3 px/s², period 6283 ms) sways the column from side to side; *Initial scale* (a radius of 0.5–12.5 px) and *End scale multiplier* grow each puff, and the birth/end alpha fades it. Try a larger wind amplitude or a shorter period for gusty smoke.
- **Sparks** (`sparks.vfx.json`): a fountain (*Extra velocity* box ±20 px/s sideways, −70 to +10 px/s vertically) under 19.6 px/s² gravity that bounces on a *Ground* 100 px below the emitter with *restitution* 0.7 and *slide* 1, so sparks skid along the floor. Two *color stops* cool each spark from white through orange and dark red. Its three discs are the original's faint glow (full and half radius at alpha 16) around a solid pixel; the glow shrinks from 4 px to nothing over the 8.3 s life.
- **Bouncing rain** (`bouncing-rain.vfx.json`): drops at 140 px/s plus 49 px/s² gravity land on the ground and on a *raised block* (x 20–46 px from the emitter). Random *restitution* 0–0.1125, *slide* 0 and a ±15 px/s *splash* make small sideways splashes. The layer's *Streak* (25 ms, at most 3 px, tail alpha 142) draws the falling drops as short fading lines.
- **Basic rain** (`basic-rain.vfx.json`): a straight 100 px/s curtain that comes to rest on the ground (restitution 0).

The ground and block positions are measured from where each particle was born, so they move with the emitter's entity. If you move an emitter, move the floor sprites to match. The VFX tab draws the ground and blocks under its preview.

Use **Build & Run** to try the buttons, or **Preview saved scene** to watch the saved assets without compiling. See `docs/Particles.md` for every recipe field and its limits.
