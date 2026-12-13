---
description: Rules for student-facing code in examples/ and templates/
condition: '.*'
scope: "tool:edit(examples/**), tool:edit(**/examples/**), tool:edit(templates/**), tool:edit(**/templates/**), tool:write(examples/**), tool:write(**/examples/**), tool:write(templates/**), tool:write(**/templates/**)"
interruptMode: never
repeatMode: once
---
This is student-facing code. Keep it plain:

- named functions, never lambdas (use `world.first_with<T>()` / `next_with<T>()` to iterate);
- comments on their own line above the code, never after it;
- `blit::update_interval_ms / 1000.0f` instead of `0.01f`;
- SDK helpers instead of hand-written ones (`docs/runbooks/sdk-modules.md`);
- nothing allocated, loaded or formatted into a `std::string` every frame in `render()`.

If you changed components, regenerate `registry.json` with the project's `blit_component_metadata` target. Never hand-edit it.
