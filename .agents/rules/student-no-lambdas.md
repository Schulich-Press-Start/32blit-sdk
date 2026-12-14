---
description: Lambdas are not allowed in examples, templates or documentation snippets
condition: '(?:^|[=(,{])[ \t]*\[[^\[\]\n]*\][ \t]*(?:\(|\{|mutable)'
scope: "tool:edit(examples/**), tool:edit(**/examples/**), tool:edit(templates/**), tool:edit(**/templates/**), tool:edit(docs/**), tool:edit(**/docs/**), tool:write(examples/**), tool:write(**/examples/**), tool:write(templates/**), tool:write(**/templates/**), tool:write(docs/**), tool:write(**/docs/**)"
interruptMode: never
repeatMode: after-gap
---
You just wrote a lambda in student-facing code or a documentation snippet. Replace it with a named function declared above its caller. If an SDK API forces a lambda, use or add a named overload or iterator, such as `world.first_with<T>()` / `next_with<T>()` or `game.find_route(navigation, start, goal)`.
