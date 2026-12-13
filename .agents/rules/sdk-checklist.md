---
description: Checklist for any change under libs/ or 32blit/ (reuse, no hot-path allocation, docs, registry)
condition: '.*'
scope: "tool:edit(libs/**), tool:edit(**/libs/**), tool:edit(32blit/**), tool:edit(**/32blit/**), tool:write(libs/**), tool:write(**/libs/**), tool:write(32blit/**), tool:write(**/32blit/**)"
interruptMode: never
repeatMode: once
---
You are changing the SDK. Before the next edit:

1. **Check `docs/runbooks/sdk-modules.md` for an existing helper.** Use the named constants (`blit::update_interval_ms`, `blit::max_render_rate`) instead of numbers.
2. **Public headers stay C++17.** `libs/world` builds without exceptions. Nothing in `render()`, `draw*()` or per-tick code may allocate, open files or parse; prepare at load and prove it with `libs/tests/support/allocation_guard.hpp`.
3. **Every new or changed public declaration** gets a `/// @brief` (and `@param` / `@return`) on the line above. Game-facing APIs must not require lambdas.
4. **Changed `SDK_COMPONENT`?** Regenerate the projects' `registry.json` with their `blit_component_metadata` target (skill `add-component-field`).
5. **Add a focused test** per behaviour (skill `add-focused-test`), run `python tools/agent_check.py <files>`, then run only the tests it lists.
