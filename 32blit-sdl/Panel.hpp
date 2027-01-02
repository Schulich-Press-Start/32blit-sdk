#pragma once

#include "../32blit/types/size.hpp"

// The screen a game was built for. Without --panel, the emulated panel is at least this large.
blit::Size game_panel_size();
