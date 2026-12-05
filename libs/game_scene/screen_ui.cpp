#include "screen_ui.hpp"

#include "graphics/surface.hpp"
#include "project_assets.hpp"
#include "scene_text.hpp"
#include "world.hpp"

#include <algorithm>
#include <charconv>
#include <cstring>
#include <exception>
#include <map>
#include <string>
#include <vector>

namespace sdk {
  namespace {
    constexpr std::string_view layout_suffix = ".ui.json";

    struct Entry {
      Entity entity;
      ScreenUi *component;
      UiScreen *layout;
    };
  }

  struct ScreenUiStack::State {
    std::map<std::string, UiScreen, std::less<>> layouts;
    std::vector<Entry> entries;

    // Back to front: larger layers first, then entity order, so the last entry is the front.
    void collect(World &world) {
      entries.clear();
      world.each<ScreenUi>([&](Entity entity, ScreenUi &component) {
        if(!std::memchr(component.asset, 0, sizeof(component.asset))) return;
        const auto found = layouts.find(std::string_view(component.asset));
        if(found == layouts.end()) return;
        entries.push_back({entity, &component, &found->second});
      });
      std::sort(entries.begin(), entries.end(), [](const Entry &a, const Entry &b) {
        if(a.component->layer != b.component->layer) return a.component->layer > b.component->layer;
        return a.entity.index() < b.entity.index();
      });
    }

    bool any_modal() const {
      return std::any_of(entries.begin(), entries.end(), [](const Entry &entry) {
        return entry.component->visible && entry.component->modal;
      });
    }
  };

  ScreenUiStack::ScreenUiStack() : state_(std::make_unique<State>()) {}
  ScreenUiStack::~ScreenUiStack() = default;
  ScreenUiStack::ScreenUiStack(ScreenUiStack &&) noexcept = default;
  ScreenUiStack &ScreenUiStack::operator=(ScreenUiStack &&) noexcept = default;

  bool ScreenUiStack::load(const SceneDocument &scene, const SceneDocument *catalogue,
                           ProjectAssets &assets, SceneError &error) {
    std::map<std::string, UiScreen, std::less<>> prepared;
    const auto visit = [&](const SceneDocument &doc) {
      for(const auto &object : doc.objects()) {
        for(auto c = object.first_component; c != scene_end; c = doc.component(c).next) {
          const auto &component = doc.component(c);
          const auto *type = doc.type(component.type);
          if(!type || std::strcmp(type->name, "ScreenUi") != 0) continue;
          const auto &file = doc.sources()[object.source].path;
          for(auto f = component.first_field; f != scene_end; f = doc.field(f).next) {
            const auto &field = doc.field(f);
            const std::string_view name = type->fields[field.field].name;
            const std::string_view value = field.value;
            if(name == "dim") {
              uint32_t dim = 0;
              const auto parsed = std::from_chars(value.data(), value.data() + value.size(), dim);
              if(parsed.ec != std::errc{} || dim > 255)
                return detail::scene_error(error, file, field.line, "ScreenUi dim must be 0..255.");
            }
            if(name != "asset" || value.empty() || prepared.count(value)) continue;
            if(value.size() <= layout_suffix.size() || value.substr(value.size() - layout_suffix.size()) != layout_suffix)
              return detail::scene_error(error, file, field.line, "ScreenUi asset must name a .ui.json layout.");
            std::string reason;
            UiScreen layout;
            try {
              if(!layout.load(*assets.json(value), assets.root(), &reason))
                return detail::scene_error(error, file, field.line, std::string(value) + ": " + reason);
            } catch(const std::exception &exception) {
              return detail::scene_error(error, file, field.line, std::string(value) + ": " + exception.what());
            }
            prepared.emplace(std::string(value), std::move(layout));
          }
        }
      }
      return true;
    };
    if(catalogue && !visit(*catalogue)) return false;
    if(!visit(scene)) return false;
    state_->layouts = std::move(prepared);
    state_->entries.clear();
    return true;
  }

  ScreenUiResult ScreenUiStack::update(World &world, blit::Size screen, const ScreenUiInput &input) {
    auto &state = *state_;
    state.collect(world);
    ScreenUiResult result;
    if(input.menu) {
      for(const auto &entry : state.entries) {
        if(!entry.component->menu_toggles) continue;
        entry.component->visible = !entry.component->visible;
        if(entry.component->visible) entry.layout->reset_focus();
        result.consumed = true;
      }
    }
    result.blocks_world = state.any_modal();
    if(result.consumed) {
      // The toggle owns this frame; a held pointer must not activate the newly shown layout.
      for(const auto &entry : state.entries) entry.layout->pointer(-1, -1, false);
      return result;
    }
    const auto front = std::find_if(state.entries.rbegin(), state.entries.rend(), [](const Entry &entry) {
      return entry.component->visible && entry.component->interactive;
    });
    if(front != state.entries.rend()) {
      auto &layout = *front->layout;
      result.entity = front->entity;
      const int x = input.pointer_x - (screen.w - layout.canvas_width()) / 2;
      const int y = input.pointer_y - (screen.h - layout.canvas_height()) / 2;
      const auto pointer = input.pointer_active ? layout.pointer(x, y, input.pointer_down) : layout.pointer(-1, -1, false);
      result.activated = pointer.activated;
      result.consumed = pointer.captured || !pointer.activated.empty();
      if(front->component->modal) {
        const auto navigation = layout.navigate(input.dx, input.dy, input.accept);
        if(result.activated.empty()) result.activated = navigation.activated;
      }
    }
    if(result.blocks_world) result.consumed = true;
    return result;
  }

  bool ScreenUiStack::blocks_world(World &world) const {
    state_->collect(world);
    return state_->any_modal();
  }

  void ScreenUiStack::draw(World &world, blit::Surface &surface) const {
    if(!surface.data || surface.bounds.empty()) return;
    state_->collect(world);
    const auto pen = surface.pen;
    for(const auto &entry : state_->entries) {
      if(!entry.component->visible) continue;
      if(entry.component->dim) {
        surface.pen = blit::Pen(0, 0, 0, int(std::min<uint32_t>(entry.component->dim, 255)));
        surface.rectangle(surface.clip);
      }
      entry.layout->draw(surface);
    }
    surface.pen = pen;
  }

  size_t ScreenUiStack::memory_size() const {
    size_t bytes = sizeof(State) + state_->entries.capacity() * sizeof(Entry);
    for(const auto &[name, layout] : state_->layouts) bytes += sizeof(layout) + 1024 + name.capacity();
    return bytes;
  }
}
