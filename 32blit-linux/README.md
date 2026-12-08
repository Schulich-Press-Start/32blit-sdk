# 32blit-linux

A port of the 32blit SDK to Linux that draws straight to the display: no window system, no SDL. 32blit games build for it unchanged, from the same project folder as the desktop (SDL) build.

| Part | Uses |
|---|---|
| Screen | DRM/KMS (`/dev/dri/card*`, through libdrm): two buffers and page flips, so no tearing and frames paced by the panel's refresh. Falls back to the framebuffer device (`/dev/fb0`, 16- or 32-bit true colour, any channel order; no vsync) |
| Buttons | Every input device under `/dev/input` (keyboards, gamepads, devicetree `gpio-keys`) |
| Audio | Vendored tinyalsa through `/dev/snd/pcmC*D*p`; native 22050 Hz mono S16 when supported, otherwise converted mono/stereo S16 |
| Files and saves | POSIX file calls |
| Time | `CLOCK_MONOTONIC` |

## Building a game

The 32blit tools must be installed. Pin `bitstring`: 32blit tools 0.7.4 fail with bitstring 5. The port also needs libdrm and pkg-config:

```sh
python3 -m pip install 32blit "bitstring<5"
sudo apt install libdrm-dev pkg-config   # Debian/Ubuntu
```

Then configure with `-D32BLIT_LINUX=ON`. For example, the 32blit examples, cloned into the folder that contains `32blit-sdk` (they look for the SDK at `../32blit-sdk`):

```sh
git clone https://github.com/32blit/32blit-examples
cmake -S 32blit-examples -B build -D32BLIT_LINUX=ON
cmake --build build -j
```

Without the flag, the same project builds for the desktop (SDL) instead.

## Building for the T113

`t113.toolchain`, in the SDK folder, builds games for the Allwinner T113-S3 (32-bit ARM Cortex-A7). Each game becomes one statically linked executable: copy it to the device and run it, nothing else to install.

The compiler is Bootlin's `armv7-eabihf` musl toolchain. Download it once (x86-64 Linux or WSL, about 80 MB, installed to `~/x-tools`), then build libdrm into it (static, about a minute):

```sh
32blit-sdk/tools/get-t113-toolchain.sh
32blit-sdk/tools/build-libdrm.sh
```

Then configure with the toolchain file instead of `-D32BLIT_LINUX=ON`:

```sh
cmake -S 32blit-examples -B build.t113 -DCMAKE_TOOLCHAIN_FILE=32blit-sdk/t113.toolchain
cmake --build build.t113 -j
```

To keep the toolchain somewhere else, pass that folder to the first script, then point CMake (and `build-libdrm.sh`) at it with `-DT113_TOOLCHAIN_DIR=<folder>/armv7-eabihf--musl--stable-2026.08-1` (or an environment variable of the same name).

The ARM executables also start on an x86 Linux PC with qemu-user installed (`sudo apt install qemu-user-binfmt`): enough to check that a game runs and draws. That's all: qemu-user doesn't pass through the ioctls the port uses for input devices and the text console, so there are no buttons and console text shows through. A 32-bit ARM virtual machine (`qemu-system-arm`) runs them fully.

## Running a game

Run it from a text console (a virtual terminal, e.g. Ctrl+Alt+F3), with nothing else drawing on the screen:

```sh
./build/sprite-test/sprite-test
```

Permissions:
- `/dev/dri/card*` and `/dev/fb0` need the `video` group;
- `/dev/input/event*` needs the `input` group:

```sh
# then log out and back in
sudo usermod -aG video,input $USER
```

Over SSH or from a desktop terminal the game still runs, but the console can't be hidden, so console text may draw over the game (a message says so).

### Options

| Option | Meaning |
|---|---|
| `--save_dir <dir>` | Folder for this game's saves. Default: `<game dir>/saves/<title>/`. Relative paths are taken from the current directory; missing folders are created |
| `--launch_path <file>` | File for the game to open, as 32blit's launcher would pass |
| `--display <backend>` | `auto` (default): DRM, or the framebuffer device if DRM can't be used (the reason is printed). `drm` or `fbdev` force one; `drm` exits with an error if DRM can't be used |
| `--scaler <mode>` | Who scales the game's screen with DRM (see "Screen sizes"): `auto` (default), `on` or `off` |
| `--info` | Print the game's metadata and exit |
| `--help` | List the options and controls |

### Controls

| 32blit button | Keyboard | Gamepad (Linux codes) |
|---|---|---|
| D-pad | Arrows or WASD | `BTN_DPAD_*` |
| A / B / X / Y | Z X C V (or U I O P) | `BTN_SOUTH` / `BTN_EAST` / `BTN_WEST` / `BTN_NORTH` |
| HOME | 1 | `BTN_SELECT` |
| MENU | 2 or Esc | `BTN_START` |
| JOYSTICK (press) | 3 | `BTN_THUMBL` |

The keyboard layout matches the desktop (SDL) build.

### Quitting

Any of these quits the game:
- hold **HOME for one second**, as on the 32blit console;
- press **Ctrl+C**;
- the game calls the engine's exit function (`blit::api.exit(is_error)`).

The exit code is 1 if the game exited with an error, otherwise 0. The console is restored on every exit, including crashes and signals. Before handing the console back, the game waits until every key is released (at most 2 seconds), so a key still held, such as HOME after holding it to quit, doesn't keep repeating into the shell.

## Audio

No additional audio library is needed. The port queries PCM capabilities, prefers
the engine's 22050 Hz mono format, and validates fallback rates/channels and buffer
sizes with the driver. The selected device and actual configuration are printed
at startup. Device permissions may require membership in the `audio` group.

The game thread owns channel state and mixing, including user sample callbacks.
Two preallocated converted periods feed a PCM-only worker; there are no audio
locks around game initialization, updates or rendering. Periods aim for roughly
10 ms, subject to hardware limits. Software and hardware buffering add latency;
long game stalls can still underrun. Partial writes retain their unwritten tail,
and the backend counts/restarts underruns rather than letting tinyalsa hide them.
Shutdown cancels nonblocking output without waiting for the hardware to drain.

Raw PCM access is exclusive. A desktop sound server or a device's launcher may
already own the PCM; platform integration must release it before starting a game
and restore it afterwards. The generic port does not stop system services. If no
supported device can be opened, the game reports the failure and runs silently.

## Display

With DRM the game takes over the display while it runs: it picks the first connected output and its preferred (native) mode, and draws into one of two buffers while the panel shows the other. Each frame is swapped in at the panel's vertical blank, so frames never tear and the game renders once per refresh. On exit it puts back what was shown before (normally the text console) and closes the device, which lets the next program (a launcher, the shell) use the display.

DRM needs the display to be free: if another program controls it (a desktop, or a launcher that is still running), `auto` falls back to the framebuffer device and says why.

Virtual machines' GPUs complete page flips at once instead of at a real vertical blank; frames are then capped just above the refresh rate, so tearing and frame pacing can only be judged on real hardware.

## Screen sizes

Without a size, `lores` is 160x120 and `hires` / `hires_palette` are 320x240. A game can ask for any other size from 96x96 up to the panel's size:

```cpp
// returns false, and keeps the current mode, if the size doesn't fit
set_screen_mode(ScreenMode::hires, PixelFormat::RGB, Size(480, 270));
```

The screen is shown at the largest whole-number scale that fits the panel, centred with black borders. For example, on a 480x272 panel:
- 160x120 shows at 2x;
- 320x240 and 480x270 show at 1x.

On a 640x480 panel, 320x240 shows at 2x and fills it.

### Who scales: the display engine or the CPU

With DRM, the display engine can do the scale step: the game's screen is converted at 1x and a plane enlarges it, so the CPU writes 4 times fewer pixels at 2x (9 times at 3x). Display engines may smooth the enlarged pixels, which blurs pixel art, so `--scaler`:

| Mode | The display engine scales when |
|---|---|
| `auto` (default) | The driver accepts the size and offers nearest-neighbour filtering (sharp pixels). Otherwise the CPU scales, as before |
| `on` | The driver accepts the size, whatever its filtering. Use it to compare sharpness and speed on a device |
| `off` | Never; the CPU always scales |

The driver is asked once per screen size (a test-only atomic commit), and the result is printed, e.g. `DRM: 160x120 shown at 2x by the display engine` or `DRM: the display engine can't show 160x120 at 4x; scaling on the CPU`. Virtual machines' GPUs (virtio-gpu) can't scale, so there the CPU always does.

`test-games/screen-sizes` steps through 160x120, 320x240, 480x270, 640x480, 96x96 and 3840x2160 with A (B goes back), and draws a checkerboard, a 1-pixel border and a diagonal to show where each size lands and how sharp it is:

```sh
cmake -S 32blit-sdk/32blit-linux/test-games/screen-sizes -B build.ss -D32BLIT_LINUX=ON
cmake --build build.ss
./build.ss/screen-sizes --scaler on
```

## Files and saves

| What | Where |
|---|---|
| Game directory | The folder holding the executable. Relative paths a game opens are looked up here |
| Save directory | `--save_dir` if given, otherwise `<game dir>/saves/<game title>/`. The title comes from `metadata.yml`; `/` becomes `_`, and `.`, `..` or an empty title become `game` |

## Unit tests

Tests for the screen fit, pixel conversion, DRM output choices and file API live in `tests/` and run on the build machine, no device needed:

```sh
cmake -S . -B build -D32BLIT_LINUX=ON -DBLIT_LINUX_TESTS=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

With `-DCMAKE_TOOLCHAIN_FILE=t113.toolchain` in place of `-D32BLIT_LINUX=ON`, the same tests build as ARM code and `ctest` runs them through `qemu-arm` (from `qemu-user`). That catches ARM-only problems such as unsigned `char` or alignment.

Add new tests as `tests/<name>_test.cpp` and list them in `tests/CMakeLists.txt`.

## Audio

Audio output is supported via ALSA (tinyalsa, BSD license). The port opens the
codec's PCM device (`hw:0,0` by default) and plays the engine's mixed audio
stream on a dedicated thread so the game loop never blocks.

| Parameter | Value |
|-----------|-------|
| Format    | Mono, signed 16-bit |
| Sample rate | 22050 Hz (`blit::sample_rate`) |
| Buffering | 256-frame periods (~11.6 ms), 3 periods |
| Underrun recovery | `pcm_prepare()`, counted, non-fatal |
| Thread    | Dedicated `std::thread`; game thread never blocks |
| Mixer     | Codec volume left at fixed level (system menu controls later) |

The `audio-test` and `waveform-demo` examples exercise this path.

## Not supported yet

- **Vsync with the framebuffer fallback:** the framebuffer device can't page-flip, so frames can tear when DRM isn't available.
- **JPEG decoding:** `blit::decode_jpeg_*` crashes on this port (the `jpeg` example builds but crashes when it decodes).
- **Multiplayer:** the link always reports "not connected".
- **Launcher and flash functions:** not supported; games are started by a separate program.
