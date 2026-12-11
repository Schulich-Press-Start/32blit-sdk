---
name: add-sdk-api
description: Add or change a public 32blit-sdk API for game developers (libs/world, libs/game_scene, 32blit/engine) with C++17 headers, doxygen, no hot-path allocation, no required lambdas, a focused test and docs. Use before adding any function, class or field to a public SDK header.
---

# Add an SDK public API

**Copy this:** `blit::PhaseTimer` (`32blit/engine/phase_timer.hpp`). It's a small, callback-free, wrap-safe API with full `/// @brief` docs and a focused test. It came from the batch D module audit (`518c6a56`), which replaced code that games had written by hand.

## Steps

1. **Check that it doesn't exist** (`docs/runbooks/sdk-modules.md`, then `git grep`). The audit found games re-implementing grid neighbours, door tracking, D-pad helpers, save records, timers and outline drawing that the SDK should have owned. If something close exists, extend it.
2. **Design for game code:**
   - named functions, overloads or iterators, never a required lambda (`World::first_with/next_with` replaced `each(lambda)`);
   - `std::string_view` for names, project-relative paths, and the `load(path, game)` + `last_error()` convention for assets;
   - named constants, not numbers (`blit::update_interval_ms`).
3. **Header rules:**
   - C++17. No exceptions in `libs/world` (`blit_world_no_exceptions` compiles it with `-fno-exceptions`);
   - `float`, with any `double` explicit (`-Wdouble-promotion`);
   - keep JSON and parsers out of public headers where you can;
   - `/// @brief`, `@param` and `@return` on the line above every public declaration, and a why-comment on each non-obvious constant. No trailing comments.
4. **Performance:**
   - allocate, parse and open files at load/prepare time only, never in `render()`, `draw*()` or per tick;
   - if a per-frame path is involved, add an allocation-guard test (`libs/tests/support/allocation_guard.hpp`; copy `libs/world/tests/no_allocation_check.cpp`).
5. **Test:** one focused test per behaviour (skill `add-focused-test`), including the edge cases (wrap, empty, out of range).
6. **Docs:**
   - how to use it, for game developers: `docs/SDKConventions.md`;
   - the API page: `docs/site/src/api/<module>.md`;
   - its row in `docs/runbooks/sdk-modules.md`.

   Change an example or template only if it now has a hand-written copy to delete. Keep student code plain.

## Done when

- `python tools/agent_check.py <files>` has no errors and no `api-docs`, `hot-path` or `tests` warnings left unexplained.
- The tests it lists pass, and the new API is used in at least one place that needed it.
