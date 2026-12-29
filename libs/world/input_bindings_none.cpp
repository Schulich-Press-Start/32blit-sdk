// sdk::InputActions on ports without keyboard or gamepad names (32blit, Pico, native Linux): binding files
// still load, so their fallback rows remap the device buttons, but keyboard and gamepad rows are skipped and every
// action reads its fallback button.
#include "input_actions.hpp"

#include "engine/engine.hpp"

#if defined(__linux__)
#include <cstdio>
#else
#include "engine/file.hpp"
#endif

namespace sdk {
  bool physical_code(InputDevice, std::string_view, uint16_t &) { return false; }

  const char *physical_name(InputDevice, uint16_t) { return nullptr; }

  std::vector<const char *> physical_names(InputDevice) { return {}; }

  bool InputActions::physical_down(Binding) { return false; }

  bool InputActions::has_physical_bindings() { return false; }

  bool InputActions::load(const std::string &path) {
    const char *name = path.empty() ? "<empty input bindings path>" : path.c_str();
    std::string text;
#if defined(__linux__)
    // Native Linux games pass filesystem paths, such as GameScene::project_asset_path(), as on the SDL port.
    std::FILE *file = path.empty() ? nullptr : std::fopen(path.c_str(), "rb");
    if(!file) {
      blit::log(blit::LogLevel::Error, "%s: Cannot open input bindings file (missing or unreadable).", name);
      return false;
    }
    char buffer[512];
    for(std::size_t read; (read = std::fread(buffer, 1, sizeof(buffer), file)) > 0;) text.append(buffer, read);
    const bool failed = std::ferror(file) != 0;
    std::fclose(file);
#else
    // Device firmware reads the SD card or an in-memory file (blit::File::add_buffer_file).
    blit::File file;
    if(path.empty() || !file.open(path)) {
      blit::log(blit::LogLevel::Error, "%s: Cannot open input bindings file (missing or unreadable).", name);
      return false;
    }
    text.resize(file.get_length());
    const bool failed = !text.empty() && file.read(0, static_cast<uint32_t>(text.size()), &text[0]) != static_cast<int32_t>(text.size());
#endif
    if(failed) {
      blit::log(blit::LogLevel::Error, "%s: Cannot read input bindings file.", name);
      return false;
    }
    return load_text(text, path);
  }
}
