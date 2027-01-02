# 32blit SDK

This is the software developer kit for 32blit. It includes the 32blit game engine, plus tooling and instructions to compile your 32blit projects on Linux, Windows and macOS.

Finished 32blit games can be released simultaneously for Linux, Windows, macOS and the 32blit using the GitHub actions in the 32blit boilerplate - https://github.com/32blit/32blit-boilerplate/

# You Will Need

Some experience writing/compiling C/C++ software is required.

OS specific docs, these cover setup and command-line builds:

* [Linux](docs/Linux.md)
* [Linux - ChromeOS](docs/ChromeOS.md)
* [Windows](docs/Windows.md)
* [Windows - WSL (Advanced)](docs/Windows-WSL.md)
* [macOS](docs/macOS.md)

If you want to run in a browser, refer to the [Emscripten docs](docs/Emscripten.md)

If you want to run on device, refer to the [32blit docs](docs/32blit.md)

How to set up your editor:

* [Visual Studio Code](docs/VSCode.md)

For scene authoring, prefabs, and live playtesting, see the [32blit Editor Guide](editor/README.md).
For game-loop, component, and asset coding patterns, see [SDK coding conventions](docs/SDKConventions.md).

# Overview of what is inside?

## 32blit

The `32blit` directory contains the API/engine for developing your game. This engine contains all the graphics, sound and game logic functionality you'll need for building a 32blit game.

## 32blit-sdl

The `32blit-sdl` directory contains an SDL2 HAL for 32blit compatible with Linux, macOS, Windows and Emscripten. You can use it to run your 32blit projects on your computer and test/debug them a little quicker.

You should be careful relying upon it, however, since `32blit-sdl` is *not an emulator* you may run into memory or performance problems when deploying your game to a 32blit console.

Native SDL uses a 320×240 panel by default, or a larger one when a 3D game's screen needs it. Run with `--panel 480x272` for the 16:9 panels, or `--panel 640x480`, to emulate a different panel (`--size 640,480` is the legacy spelling); the panel must be at least 160×120 and at most 4096 pixels per side. The default game screen is still 160×120 in lores or 320×240 in hires. A game can request explicit bounds from 96×96 up to the panel size. The screen is centered at the largest whole-number scale that fits, with black borders. Changing the window size does not change the emulated panel or the game screen.

Native SDL also warns when game updates and rendering together exceed 16.6 ms for a frame, at most once per second. These panel and timing changes do not affect Emscripten builds.

Run a native SDL or Linux game with `--fps` to show the optional **Render FPS** HUD (off by default). It measures completed game render callbacks over windows of at least one second, not fixed updates, requested frame rate, repeated presents or LCD scanout. The first frame establishes the clock anchor; until the first window completes the HUD shows `--.-`. A pause is included in the next measurement; without a new render the last displayed measurement stays unchanged.

Ordinary games and custom ports can use the same allocation-free C++17 API through `32blit.hpp` (or `engine/fps.hpp`):

```cpp
blit::FrameRateCounter frame_rate;

// After each completed game render, before presenting:
frame_rate.frame(actual_monotonic_ms);
blit::draw_fps(blit::screen, frame_rate, blit::Point(2, 2));
```

`fps_tenths()` returns the last measured rate in tenths; `reset()` clears a session. Pass actual monotonic milliseconds, not a paused or stepped simulation clock. Unsigned 32-bit clock wrap works; a backwards clock or gap of at least $2^{31}$ ms starts a fresh measurement. The HUD formats only when a measurement completes, uses the tiny built-in font, and restores the surface's pen, clip, alpha and mask. It draws independently of the game's clip and mask; paletted surfaces use their lightest and darkest nontransparent palette colours. Enabling it does not change simulation or frame limits.

With `-DBLIT_WORLD_TESTS=ON`, build just `blit_fps_tests`, `blit_render_timing_tests`, `blit_frame_status_tests` and `blit_frame_rate_sdl_tests`, then run `ctest --test-dir <build> -C Release -R 'Engine\.(FrameRateCounter|RenderTiming)|Simulator\.(FrameStatus|FrameRateHUD)' --output-on-failure`. The SDL HUD regression opens a real window and exercises the render worker and native texture path; it needs a graphical desktop. Linux's `-DBLIT_LINUX_TESTS=ON` registers the same portable counter, surface and cadence regressions without requiring a window.

## 32blit-stm32

The `32blit-stm32` directory contains the STM32 HAL for 32blit, compatible with the STM32H750. Once you're ready to get your project running on a 32blit console you will need to ensure you have the `gcc-arm-none-eabi` toolchain installed and then follow the instructions below for [Building & Running On 32Blit](docs/32blit.md)

## Examples / Projects

The [32blit-examples](https://github.com/32blit/32blit-examples) repository contains example projects, these can be built into both SDL or STM32 binaries and cover a range of techniques from simple concepts to complete games.

Refer to the OS/platform specific documentation files in the `docs/` folder for instructions on how to compile and run these examples.

Before configuring or building an official examples checkout with this SDK, run `python ci/prepare_examples.py PATH_TO_EXAMPLES` from the SDK root. This applies the versioned bounded-particle API migration used by CI, without changing unrelated examples. See [particle migration and local build instructions](docs/Particles.md#official-examples-and-the-api-cutover) for the supported upstream revision and fail-closed behavior.

To get started writing your own game, you should use the 32blit boilerplate - https://github.com/32blit/32blit-boilerplate/

For a game made with the editor, read [Getting started](docs/site/src/start/getting-started.md) and then build [Your first game](docs/site/src/start/first-game/your-first-game.md). The whole documentation is a website: build it with `python docs/site/build_site.py` and open `docs/site/html/index.html`. Scene games use `sdk::GameScene` and `blit_scene_game`; low-level games can continue to use `blit_executable` and draw directly.

The games in `examples/` are described in [Example projects](docs/site/src/start/examples.md). See the [scene editor roadmap](docs/EditorRoadmap.md) and [Garden Walk](examples/garden-walk/) for a top-down example with a scrolling camera and editor-authored collision tiles. For 3D, play [Amberwell Courtyard](examples/amberwell-courtyard/), a third-person duel, and [Cold Circuit](examples/cold-circuit/), a first-person raid.

## Licence

The SDK is under the [MIT licence](LICENSE). Work by others that it contains or downloads is listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). A game build writes the notices it needs into `LICENSES.txt` next to the game; see [Sharing your game](docs/site/src/start/sharing.md).

## Help & Support

Join the 32blit community on:

* Discord (Chat) - https://discord.gg/7qM9ftC
* Discourse (Forum) - https://forums.pimoroni.com/c/32blit/21

## Troubleshooting

If you see `cannot create target because another target with the same name already exists` you've probably run `cmake ..` in the wrong directory (the project directory rather than the build directory), you should remove all but your project files and `cmake ..` again from the build directory.

If you are getting complaints on WSL / Linux about python modules missing, you may have accidentally installed them with sudo. When using pip3 to install modules do not use sudo, this will make sure that modules are installed for the current user.

