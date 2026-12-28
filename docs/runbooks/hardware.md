# Hardware & Linux Port Runbook (`32blit-linux`, Miyoo / Onion OS, T113-S3)

Use this before touching `32blit-linux/`, `t113.toolchain`, or running on-device tests. Full port reference: [32blit-linux/README.md](../../32blit-linux/README.md) and [docs/3DPerformance.md](../3DPerformance.md#t113-and-other-device-bring-up-boundaries).

## 1. Target & Ownership Boundaries

| Target | Display & Audio | Status & Boundary |
| --- | --- | --- |
| **PC / generic Linux (`-D32BLIT_LINUX=ON`)** | DRM/KMS (`/dev/dri/card*`, double-buffered page flips) with `/dev/fb0` fallback; no built-in audio output yet in stock port | Portable SDK port. Run from a VT (`video` + `input` groups). |
| **Allwinner T113-S3 (`t113.toolchain`)** | Bootlin `armv7-eabihf` musl static binary (`cortex-a7`, `neon-vfpv4`, `hard`, `-static`) | **Compile/QEMU only; physical T113 runtime is unverified.** |
| **Miyoo Mini Plus (Onion OS)** | 640×480 `/dev/fb0` (private MI GFX 180° hybrid presenter or CPU fbdev); ALSA PCM (`card0/pcm0p/sub0`) | Private test target. Proprietary MI headers/libs/helpers are **never** public SDK prerequisites. |

- **Identify the actual board first:** Never assume a board is ARMv7 T113 from its name (for example, some Tina Linux boards are `riscv64` / `sun20iw1p1`). Check `uname -m`, `/proc/cpuinfo`, and `/sys/class/graphics/fb0/*` before deploying.

## 2. Safe Device Operation (Miyoo / Onion OS)

When launching a foreground binary or test harness on Miyoo / Onion OS:
1. **Never blindly `killall` system services** or overwrite installed menu apps/saves during ad-hoc tests.
2. **Capture state before touching anything:** `scaling_governor`, `scaling_min_freq`, `scaling_max_freq`, `/sys/class/graphics/fb0/pan`, and a `/dev/fb0` snapshot.
3. **Install an `EXIT` trap (`trap restore EXIT`)** that restores the framebuffer, pan, CPU governor/min/max frequencies, and any stopped `keymon` / `audioserver` on normal exit, error, `HUP`, `INT`, or `TERM`.
4. **Menu / keymon handoff:** A normal Onion App launch has already exited `MainUI` into `runtime.sh`. If stopping `keymon` for foreground input ownership, wait for its PID to exit and restart it on exit.
5. **Clean up:** Remove temporary test binaries/logs from scratch directories after tests finish.
6. **New launcher apps:** `MainUI` lists a new `/mnt/SDCARD/App/<name>` folder only after it restarts. `launch.sh` must have LF line endings; a CRLF shebang fails with `not found`. To run an App the way the menu does, write its command to `/tmp/cmd_to_run.sh` and SIGKILL `MainUI`; `runtime.sh` runs the command and restarts the menu afterwards. After SIGTERM, `MainUI` sometimes discarded the command.
7. **Scripted input:** there is no `/dev/uinput`. `EV_KEY` events written to `/dev/input/event0` reach the game, but `gpio_keys_polled` reports the real (released) key at its next poll, about 17 ms later. A single injected press can fall between two game polls and be missed, a burst of presses can count more than once, and a hold such as the 1 s HOME exit cannot be produced. Check the game's log after each injected press, and send SIGTERM to end the game; the SDK port shuts down through the same path.

### 2a. Stock firmware (no Onion OS) launcher contract

A data-only card (root holds `miyoo354/`, `Emu/`, `Roms/`, `App/` and **no** `.tmp_update/`) boots stock firmware from NAND. Stock games still run: the static musl binary is the same, only the launcher differs.

- **The contract is `App/<name>/config.json`**, read by stock `MainUI` itself: keys `label`, `icon`, `iconsel`, `launch`, `description`. It runs the `launch` script directly. There is **no** `.emu` shim and no `games_list` key needed; the entry appears under the menu's **App** page (`en.lang` key 107), not Games.
- **Same folder layout works on both firmwares.** Onion and stock read the identical `App/<name>/config.json`, so one entry serves both. Onion-only extras must be guarded: the Minecraft port's scripts already test `-x /mnt/SDCARD/.tmp_update/bin/prompt` and fall back to `echo`, so they need no patch.
- **Stock gives no SSH, telnet, FTP or web file server** (those are Onion Tweaks). For logs on a stock card, read `App/<name>/session/launch.log` off the card in the PC, or keep Onion on the dev card.
- **Stock's own menu services still hold the audio device** (`miyoo354/app/audioserver`) and the input reader (`keymon`). Handoff is the same as section 2 items 3 and 4: capture `audioserver`'s exe path and its level argument from `/proc/<pid>/cmdline`, SIGTERM it, wait for `pcm0p/sub0/status` to clear `owner_pid`, and restart it on exit.
- **`mi_gfx_helper` ships beside the game.** The MI GFX presenter needs a native glibc (not musl) binary linking the vendor `libmi_gfx`; the device's `/config/lib` and `/customer/lib` carry those vendor libs on both firmwares, so the staged helper runs unmodified on stock. Set `SPS_MI_GFX_HELPER` to that per-app copy.

## 3. Hardware & OS Nuances Checklist

- **BusyBox gotchas:**
  - `timeout` requires `-t <seconds>` (`timeout -t 10 ./cmd`, **not** GNU `timeout 10 ./cmd`).
  - `/bin/sh` is BusyBox `ash`: write strict POSIX sh (`set -eu`); avoid bashisms (`pipefail`, arrays, `[[ ]]`).
  - `ps`, `pidof`, `date`, and `dd` have reduced flags; test flag support before relying on it in a script.
- **CPU clock & governor:**
  - Acceptance clock on Miyoo is **1 GHz (`1000000` kHz)**; 1.2 GHz is diagnostic only.
  - Check **observed** `/sys/devices/system/cpu/cpu0/cpufreq/cpuinfo_cur_freq` before and after runs. Always restore original `ondemand` policy and min/max bounds (`400000` / `1200000` kHz) on exit.
- **Thermal:**
  - Stock Miyoo exposes no standard `/sys/class/thermal/thermal_zone*` sensor. Short runs never prove sustained thermal stability.
- **Coarse timers & `FramebufferWait` (`32blit-linux/framebuffer_wait.cpp`):**
  - Stock Miyoo `CLOCK_MONOTONIC` reports **10 ms (`10,000,000 ns`)** resolution; short sleeps (`1–5 ms`) snap to the shared 10 ms kernel tick grid.
  - `FramebufferWait` calibrates timer-tick phase from successful sleeps and uses `FBIO_WAITFORVSYNC` only when its predicted arrival precedes the timer wake. High-res kernels keep timed sleep.
  - **Never busy-spin** a core to hide coarse kernel timers.
- **Audio handoff (Onion `audioserver` vs ALSA):**
  - Onion's `audioserver -7` holds `/proc/asound/card0/pcm0p/sub0` exclusively at **8 kHz stereo**.
  - Games requiring **48 kHz mono ALSA** must stop `audioserver`, poll `/proc/asound/card0/pcm0p/sub0/status` until `owner_pid` disappears, call `sdk::AudioCues::set_native_output_available(true)` only after opening output (and `false` before closing), and restore `audioserver` on exit.
  - **TinyALSA + musl time64 caveat (`pcm_wait`):** On Linux `<5.6` kernels (32-bit `time_t`, such as Miyoo Linux 4.9), musl's `ioctl()` time64 fallback for `SNDRV_PCM_IOCTL_STATUS` writes 144 bytes into a 128-byte `struct snd_pcm_status` on `POLLERR` (XRUN), tripping `__stack_chk_fail` (`SIGILL`). Pad the stack buffer with trailing headroom (`+32` B) in `pcm_wait` so both old and new kernels stay safe.
  - **Avoiding launch/shutdown speaker pops (T113-S3 & Linux bring-up):**
    - *Hardware:* Wire the speaker amp mute/shutdown (`EN`/`SD`) pin to a GPIO controlled by the ALSA DAPM driver (`simple-audio-card` / `pa-pin`); bring up DAC bias and wait for DC to settle before unmuting, and mute 10–20 ms before stopping the DAC. Prefer amps with soft-ramp pop suppression and proper DC-blocking caps + bleed resistors.
    - *Software / OS:* Keep one fixed hardware sample rate (e.g., 48 kHz) across launcher and games (or share via ALSA `dmix` / system mixer) so launching a game does not re-clock the codec; pre-roll/post-roll ~10 ms of silence with a 2–5 ms fade ramp on open/close, and keep codec DAPM `pmdown_time` nonzero.
- **Framebuffer, tearing & T113 DRM/KMS:**
  - SDK RGB565 is **red-low**. Validate channel order, stride, scaling, and 180° rotation with generated primary-color/checker patterns before trusting game visuals.
  - Never treat a MI GFX / DMA fence completion as proof of tear-free LCD scanout. Blitting directly to the single visible `/dev/fb0` page causes horizontal scanout shear/wobble on moving vertical objects; double-buffered `FBIOPAN_DISPLAY` eliminates that shear, while a synchronous `FBIO_WAITFORVSYNC` inside `present()` quantizes any >16.67 ms frame down to 30/20 FPS.
  - On Miyoo, `FBIOPAN_DISPLAY` blocks until the next vblank (about 16.7 ms per call). A presenter that pans before returning to the game, combined with the loop's own 60 Hz vblank/timer pacing, held 18 ms frames for three refreshes (19.9 fps). Pan after replying, read the next frame only after the pan returns, and let that pan be the only pacing wait (no loop cap). See [Lighting, texturing and presentation](../3DPerformance.md#lighting-texturing-and-presentation-on-the-miyoo-at-1-ghz).
  - After a page-flip run the sysfs `pan` can read back `0,480` even after the restore wrote `0,0`. Re-read it and write it again before declaring the menu restored.
  - On **T113-S3**, `32blit-linux` uses **DRM/KMS (`display_drm.cpp`)** with non-blocking double-buffered `drmModePageFlip` and flip-completion events—avoiding both single-page tearing and blocking fbdev vsync stalls (still requires physical T113 verification on bring-up).
- **Input (`evdev` & `gpio_keys_polled`):**
  - `gpio_keys_polled` reasserts held key state on a **~10 ms** polling interval; do not assume sub-10 ms edge timing.
  - On exit (e.g., 1 s HOME hold), wait for keys to release (bounded to 2 s, as `32blit-linux` does) so held keys do not leak back into the launcher or shell.

## 4. What NOT to Claim

| Evidence you have | Do **NOT** claim |
| --- | --- |
| `t113.toolchain` compile/link or `qemu-arm` pass | Physical T113-S3 runtime, memory fit, or FPS |
| Miyoo Mini Plus measurements | Transferable T113-S3 speed, timer precision, or affinity |
| MI GFX / DMA fence completion | Tear-free or unique physical LCD scanout FPS |
| Short 1–2 minute benchmark window | Sustained thermal stability |
| `blit_renderer_bench` offscreen rate | Full game-loop or displayed FPS |
| Pose interpolation or duplicate presents | Unique simulation frames or stable 60 FPS |

## 5. Scoped Verification Commands

Start with `python tools/agent_check.py <files you changed>`. It catches IP addresses, local paths, tokens and lost content, and prints the `32blit-linux` tests that cover your files. It can't recognise device hostnames, so check those yourself.

**Host `32blit-linux` unit tests (no device or display needed):**
```sh
cmake -S . -B build/linux-tests -D32BLIT_LINUX=ON -DBLIT_LINUX_TESTS=ON
cmake --build build/linux-tests --target blit_framebuffer_wait_tests blit_fps_tests blit_render_timing_tests blit_audio_mix_tests blit_linux_tests
ctest --test-dir build/linux-tests --output-on-failure
```

**ARM cross-compiled unit tests via `qemu-arm` (catches ARM alignment / unsigned `char` issues):**
```sh
cmake -S . -B build/t113-tests -DCMAKE_TOOLCHAIN_FILE=t113.toolchain -DBLIT_LINUX_TESTS=ON
cmake --build build/t113-tests --parallel 2
ctest --test-dir build/t113-tests --output-on-failure
```

**Bare 3D device compile check (STM32 + T113):**
```sh
bash tools/check-3d-devices.sh build/three-d-devices
```
