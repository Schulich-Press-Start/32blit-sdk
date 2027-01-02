// The panel of a game that does not bring its own size; libs/three_d/CMakeLists.txt gives 3D games theirs.
// There should be nothing else in this file: the linker then takes it out of the library only when the game has none.
// Not weak, because MinGW never takes a weak symbol out of a library.
#include "Panel.hpp"

blit::Size game_panel_size() { return {0, 0}; }
