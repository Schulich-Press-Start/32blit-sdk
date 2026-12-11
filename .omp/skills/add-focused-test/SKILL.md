---
name: add-focused-test
description: Write a small, focused, deterministic test in 32blit-sdk (editor Editor.* tests, libs GoogleTest suites, allocation-guard programs) and register it. Use for any behaviour change or bug fix in editor/, libs/ or 32blit/.
---

# Add a focused test

One test checks one behaviour, has a name that says what that behaviour is, and fails without your change. Earlier work shipped tests that can't fail (`CHECK(x == x)`, a test of `std::swap`), tests that pin incidental defaults, omnibus tests with five behaviours in one, and UI changes with no test at all.

## Where it goes

| Code under test | Framework | Copy this | Register |
|---|---|---|---|
| `editor/*.hpp/.cpp` | `editor/tests/check.hpp` (`CHECK`, `throws`, `TemporaryFolder`) | `editor/tests/layout_math_test.cpp` (pure), `editor/tests/numeric_field_test.cpp` (ImGui interaction) | `editor_test(Name SOURCES tests/x_test.cpp <sources> LIBS ...)` in `editor/CMakeLists.txt`; runs as `Editor.Name` |
| `libs/world/*` | GoogleTest | `TEST(Scene, ColliderMaskRoundTripsAndDefaultsToEveryCategory)` in `libs/world/tests/scene_test.cpp` | add the file to `blit_world_tests` in `libs/world/tests/CMakeLists.txt` |
| `libs/game_scene/*` | GoogleTest, or a plain program with `libs/tests/support/check.hpp` | `libs/game_scene/tests/save_record_test.cpp` | `game_scene_module_tests` or `add_test(NAME GameScene.X ...)` in `libs/game_scene/tests/CMakeLists.txt` |
| "this doesn't allocate" | `libs/tests/support/allocation_guard.hpp` + `check.hpp` (its own binary: it replaces `operator new`) | `libs/world/tests/no_allocation_check.cpp` | `add_test(NAME NoAllocation.X ...)` |
| `32blit/engine/*` | GoogleTest next to the source (`32blit/engine/fps_test.cpp`) | `fps_test.cpp` | `32blit-sdl/CMakeLists.txt` under `BLIT_WORLD_TESTS` |

Use the shared harness. Never paste another `CHECK` macro, `operator new` counter or API stub; use `libs/tests/support/api_stub.hpp`.

## Rules

- **Assert what the code produces,** in literals where you can (`EXPECT_EQ(key, "320x240")`), not a copy of the implementation's formula.
- **For a bug fix,** write the test first and see it fail.
- **Make it deterministic:** no wall clock, no real display, no network. Seed randomness. Use `TemporaryFolder` for files. It must be safe to run in parallel with the rest of the suite.
- **Don't add tests for** registration only, wiring, echoed defaults, "doesn't throw" on its own, or "the size grew".
- **Put the test in the module that owns the code.** An SDK round trip belongs in libs tests, not in an editor test.

## Run only it

`python tools/agent_check.py <changed files>` prints the build target and the `ctest -R` pattern for every test that covers them. Run exactly those. Never run the full suite or build every example.
