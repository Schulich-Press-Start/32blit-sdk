---
description: Comments go on their own line above the code, never after it
condition: '[;{})\w\]>][ \t]+//'
scope: "tool:edit(**/*.cpp), tool:edit(**/*.hpp), tool:edit(**/*.h), tool:edit(**/*.c), tool:write(**/*.cpp), tool:write(**/*.hpp), tool:write(**/*.h), tool:write(**/*.c)"
interruptMode: never
repeatMode: after-gap
---
You just put a comment after code on the same line. This repo puts each comment on its own line above the code it explains, and only when the reason isn't obvious from the code. That includes `///<` member docs: write `/// @brief ...` above the member instead.
