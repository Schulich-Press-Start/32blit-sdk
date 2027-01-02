// The panel of a game that does not bring its own size; libs/three_d/CMakeLists.txt gives 3D games theirs.
// There should be nothing else in this file so that the VS linker drops it when not needed
#include "Panel.hpp"

#ifndef _MSC_VER
[[gnu::weak]]
#endif
blit::Size game_panel_size() { return {0, 0}; }
