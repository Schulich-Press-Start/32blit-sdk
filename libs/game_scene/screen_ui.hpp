#pragma once

#include "registry.hpp"
#include "ui_screen.hpp"
#include "types/size.hpp"

#include <cstddef>
#include <memory>
#include <string_view>

namespace sdk {
  class ProjectAssets;
  class SceneDocument;
  class World;
  struct SceneError;

  /// One frame of pressed edges and pointer state, in screen pixels.
  struct ScreenUiInput {
    int dx = 0, dy = 0;
    bool accept = false, menu = false;
    bool pointer_active = false, pointer_down = false;
    int pointer_x = 0, pointer_y = 0;
  };

  struct ScreenUiResult {
    Entity entity{};              ///< The layout that received input, if any.
    std::string_view activated{}; ///< Button ID; valid until the next successful load.
    bool consumed = false;        ///< Ignore this frame's world input.
    bool blocks_world = false;    ///< A modal layout is visible: pause world simulation.
  };

  /// Prepared layouts for every ScreenUi component in a scene. The World owns
  /// visibility and the other fields; each layout keeps its own focus.
  /// Entities that name the same asset share that layout and its focus.
  class ScreenUiStack {
  public:
    ScreenUiStack();
    ~ScreenUiStack();
    ScreenUiStack(ScreenUiStack &&) noexcept;
    ScreenUiStack &operator=(ScreenUiStack &&) noexcept;

    /// Prepare the layouts named by placements and prefabs in both documents.
    /// Failure reports the source line and leaves this stack unchanged.
    bool load(const SceneDocument &scene, const SceneDocument *catalogue, ProjectAssets &, SceneError &);

    /// Requires an attached ComponentPool<ScreenUi>. MENU toggles `menu_toggles`
    /// layouts first; then the front visible interactive layout takes the pointer,
    /// and also D-pad/accept if it is modal.
    ScreenUiResult update(World &, blit::Size screen, const ScreenUiInput &);
    bool blocks_world(World &) const;
    /// Draw visible layouts back to front, centered and unscaled, each after its dim.
    void draw(World &, blit::Surface &) const;
    size_t memory_size() const;

  private:
    struct State;
    std::unique_ptr<State> state_;
  };
}
