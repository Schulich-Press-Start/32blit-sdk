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

  /// @brief One frame of pressed edges and pointer state, in screen pixels.
  struct ScreenUiInput {
    /// @brief D-pad steps pressed this frame: -1, 0 or 1 on each axis.
    int dx = 0, dy = 0;
    /// @brief Accept (A) and MENU pressed this frame.
    bool accept = false, menu = false;
    /// @brief The pointer is over the screen, and its button is held.
    bool pointer_active = false, pointer_down = false;
    /// @brief The pointer went down this frame. With pointer_down false it was also released,
    /// and update() applies the press before the release so the tap still activates.
    bool pointer_pressed = false;
    /// @brief Pointer position in screen pixels.
    int pointer_x = 0, pointer_y = 0;
  };

  /// @brief What the ScreenUi layouts did with one frame of input.
  struct ScreenUiResult {
    /// @brief The layout that received input, if any.
    Entity entity{};
    /// @brief Button ID; valid until the next successful load.
    std::string_view activated{};
    /// @brief Ignore this frame's world input.
    bool consumed = false;
    /// @brief A modal layout is visible: pause world simulation.
    bool blocks_world = false;
  };

  /// @brief Prepared layouts for every ScreenUi component in a scene. The World owns
  /// visibility and the other fields; each layout keeps its own focus.
  /// Entities that name the same asset share that layout and its focus.
  class ScreenUiStack {
  public:
    ScreenUiStack();
    ~ScreenUiStack();
    ScreenUiStack(ScreenUiStack &&) noexcept;
    ScreenUiStack &operator=(ScreenUiStack &&) noexcept;

    /// @brief Prepare the layouts named by placements and prefabs in both documents.
    /// Failure reports the source line and leaves this stack unchanged.
    /// @param scene The scene or snapshot being loaded.
    /// @param catalogue The authored scene behind a snapshot, or null.
    /// @param assets Asset service of the project.
    /// @param error Receives the source line and reason on failure.
    /// @return true when every named layout loaded.
    bool load(const SceneDocument &scene, const SceneDocument *catalogue, ProjectAssets &assets, SceneError &error);
    /// @brief Reserve per-frame storage so update() and draw() never allocate.
    /// @param entities The World's entity capacity, the most ScreenUi components it can hold.
    void reserve(uint16_t entities);

    /// @brief Requires an attached ComponentPool<ScreenUi>. MENU toggles `menu_toggles`
    /// layouts first; then the front visible interactive layout takes the pointer,
    /// and also D-pad/accept if it is modal. Collects the World's layouts once per call.
    /// @param world The scene's world.
    /// @param screen Screen size in pixels; layouts are centred in it.
    /// @param input This frame's input.
    /// @return What the layouts did.
    ScreenUiResult update(World &world, blit::Size screen, const ScreenUiInput &input);
    /// @brief Test whether a visible modal layout should pause the world.
    /// @param world The scene's world.
    /// @return true while any visible ScreenUi is modal.
    bool blocks_world(World &world) const;
    /// @brief Draw visible layouts back to front, centered and unscaled, each after its dim.
    /// @param world The scene's world.
    /// @param target The surface to draw on.
    void draw(World &world, blit::Surface &target) const;
    /// @brief Estimated heap bytes held by the prepared layouts, for cache budgets.
    /// @return Approximate bytes.
    size_t memory_size() const;

  private:
    struct State;
    std::unique_ptr<State> state_;
  };
}
