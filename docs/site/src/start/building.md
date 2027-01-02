---
title: Building on Windows
order: 20
summary: Installing a compiler (MSVC, or MinGW-w64 GCC through MSYS2) and building a game and the editor.
---

A scene game is an ordinary CMake project. Its `CMakePresets.json` has one Windows preset for each supported compiler:

| Preset | Compiler | Build folder | Executable |
| --- | --- | --- | --- |
| `windows` | Microsoft Visual C++ (MSVC) | `build-windows` | `build-windows/Debug/game.exe` |
| `windows-mingw` | MinGW-w64 GCC from MSYS2 UCRT64, with Ninja | `build-mingw` | `build-mingw/Debug/game.exe` |

Pick one compiler. Never point both at the same build folder. Paths with spaces work.

## Option A: MSVC

1. Install [Visual Studio Build Tools](https://visualstudio.microsoft.com/visual-cpp-build-tools/) (or Visual Studio) with the **Desktop development with C++** workload. It includes the MSVC x64 compiler and a Windows SDK.
2. Install [CMake](https://cmake.org/download/) 3.21 or later and choose **Add CMake to the system PATH**.
3. Open a new terminal and check that `cmake --version` works.

The `windows` preset uses CMake's default generator, which is the newest installed Visual Studio, so you do not need a developer command prompt. The first configure downloads the SDL2, SDL2_image and SDL2_net development packages for MSVC into the SDK's `vs/sdl` folder. That needs an internet connection once.

From the project folder:

```powershell
cmake --preset windows "-D32BLIT_DIR=C:/path/to/32blit-sdk"
cmake --build build-windows --config Debug --target game
.\build-windows\Debug\game.exe
```

`32BLIT_DIR` tells CMake where the SDK is. You can leave it out when the `32BLIT_DIR` environment variable is set, when the SDK is a sibling folder named `32blit-sdk`, or when the project is two levels inside the SDK (like `examples/garden-walk`). The editor sets the environment variable for the builds it starts.

## Option B: MinGW-w64 GCC with MSYS2

1. Install [MSYS2](https://www.msys2.org/).
2. Open the **MSYS2 UCRT64** shell (not the plain MSYS shell) and update it with `pacman -Syu`. If it asks you to close the window, reopen UCRT64 and run the command again.
3. Install the compiler, build tools and SDL packages:

```bash
pacman -S --needed mingw-w64-ucrt-x86_64-{gcc,cmake,ninja,SDL2,SDL2_image,SDL2_net}
```

4. Check that `echo "$MSYSTEM"` prints `UCRT64` and that `which g++ cmake ninja` lists paths under `/ucrt64/bin`.

Build from the same UCRT64 shell, so the compiler and its DLLs are on `PATH`:

```bash
cd '/c/Games/My Game'
cmake --preset windows-mingw "-D32BLIT_DIR=$(cygpath -m /c/path/to/32blit-sdk)"
cmake --build build-mingw --target game
./build-mingw/Debug/game.exe
```

The preset sets `CMAKE_PREFIX_PATH` from `MINGW_PREFIX`, so CMake finds the MSYS2 SDL packages. After each build the scene-game CMake code copies the DLLs the executable imports (SDL and the GCC runtime) next to it.

### Using MSYS2 from the editor

The editor runs the preset named in the project's `blit-project.json`. To build with MSYS2, change the `windows` section of the manifest:

```json
"windows": {
  "preset": "windows-mingw",
  "build_dir": "build-mingw",
  "exe": "build-mingw/Debug/game.exe"
}
```

Then start the editor from the UCRT64 shell, so it inherits the compiler's `PATH`, and reopen the project.

## Building from VS Code

VS Code works with both compilers.

1. Install the extensions **C/C++** and **CMake Tools**.
2. Choose **File > Open Folder...** and open the project folder itself, the one with `CMakeLists.txt`.
3. If the SDK is not found by itself, set the environment variable `32BLIT_DIR` to the SDK folder and restart VS Code. For MSYS2, start VS Code from the UCRT64 shell.
4. Press <kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>P</kbd>, run **CMake: Select Configure Preset** and choose `windows` or `windows-mingw`. Then run **CMake: Configure**.
5. Press <kbd>F7</kbd> to build.

If VS Code underlines `#include "32blit.hpp"`, run **C/C++: Change Configuration Provider** and choose **CMake Tools**.

## The game target

The important part of `CMakeLists.txt` in a new project looks like this:

```cmake
cmake_minimum_required(VERSION 3.21)
project(scene_game LANGUAGES C CXX)

option(BLIT_SCENE_3D "Enable registered 3D scenes in this game" OFF)
find_package(32BLIT CONFIG REQUIRED COMPONENTS Scene
    HINTS ENV 32BLIT_DIR
    PATHS "${CMAKE_CURRENT_SOURCE_DIR}/../32blit-sdk" "${CMAKE_CURRENT_SOURCE_DIR}/../..")

if(BLIT_SCENE_3D)
    blit_scene_game(game THREE_D PRECOMPILED_HEADERS SOURCES game.cpp)
else()
    blit_scene_game(game PRECOMPILED_HEADERS SOURCES game.cpp)
endif()
```

- `BLIT_SCENE_3D` follows `scene3d` in `blit-project.json`, which **File > 3D Game** in the editor changes. Without the editor, write `"scene3d": true` there yourself. The value in the `option` line only counts for a project without that setting.
- `blit_scene_game(target SOURCES ...)` builds a desktop game linked with the World and Game scene libraries. Add `THREE_D` to link the 3D renderer as well.
- `PRECOMPILED_HEADERS`, as in `blit_scene_game(game PRECOMPILED_HEADERS SOURCES game.cpp)`, makes rebuilding an edited source about twice as fast in Visual Studio Debug builds. New projects have it; add it to an older project yourself. It includes `game_scene.hpp` before every C++ source and uses about 80 MB in the build folder. Keep the `#include` lines in your sources: Release, Linux and handheld builds don't precompile. Leave it out if a source must define a macro, such as `_USE_MATH_DEFINES`, before the first standard header.
- Before each build it copies the project's manifest, scenes and assets into a `data` folder next to the executable. You never list image files in CMake.
- `blit_component_metadata(target registry.json sources...)` builds a small tool that writes `registry.json`, the list of components the editor offers. Add every source file that registers a component with `SDK_COMPONENT` to both the game and this list. See [World and scenes](../api/world.md#your-own-components).

## Release builds

Debug builds use the MSVC debug runtime, which you may not redistribute. For a build to share:

```powershell
cmake --build build-windows --config Release --target game
cmake --install build-windows --config Release --prefix dist
```

With MSYS2, configure a separate Release folder and install from it:

```bash
cmake --preset windows-mingw -B build-mingw-release -DCMAKE_BUILD_TYPE=Release "-D32BLIT_DIR=$(cygpath -m /c/path/to/32blit-sdk)"
cmake --build build-mingw-release --target game
cmake --install build-mingw-release --prefix dist
```

Share all of `dist/bin/`: the executable, its DLLs, the `data` folder and `LICENSES.txt`. See [Sharing your game](sharing.md). The install step adds the redistributable MSVC runtime for MSVC Release builds, and the imported DLLs for MinGW builds.

## Building the editor

From the SDK root, with MSVC:

```powershell
cmake -S editor -B build-editor "-DSDL2_DIR=$PWD/vs/sdl/SDL2-2.28.5/cmake"
cmake --build build-editor --config Release
.\build-editor\Release\32blit-editor.exe --project C:\Games\MyGame
```

The SDL folder exists after any MSVC game build has configured once. CMake downloads the editor's other dependencies at pinned versions.

> Note: Cross-compiling a Windows executable from Linux or WSL with the SDK's `mingw.toolchain` file is also possible, but it is not covered here. The editor and the scene-game presets expect one of the two native Windows compilers above.
