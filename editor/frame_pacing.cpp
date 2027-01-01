#include "frame_pacing.hpp"

#include <SDL.h>

namespace editor {
  void wake_editor() {
    static const Uint32 type = SDL_RegisterEvents(1);
    SDL_Event event{};
    event.type = type;
    SDL_PushEvent(&event);
  }
}
