---
description: Writing a whole source or doc file can silently drop content
condition: '.*'
scope: "tool:write(**/editor/**), tool:write(**/libs/**), tool:write(**/32blit/**), tool:write(**/examples/**), tool:write(**/templates/**), tool:write(**/docs/**), tool:write(**/tools/**), tool:write(**/AGENTS.md), tool:write(editor/**), tool:write(libs/**), tool:write(32blit/**), tool:write(examples/**), tool:write(templates/**), tool:write(docs/**), tool:write(tools/**)"
interruptMode: never
repeatMode: after-gap
---
You used `write` on a repository file. If it already existed, you replaced all of it.

1. Run `git diff --stat -- <file>`, and confirm every removed line was meant to go. An earlier whole-file rewrite lost 852 lines of `libs/world/scene.cpp`.
2. Keep the file's original line endings.
3. Next time, change existing files with `edit`. `python tools/agent_check.py` warns about content loss and mixed line endings.
