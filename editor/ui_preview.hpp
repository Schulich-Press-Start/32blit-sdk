#pragma once

#include "font_asset.hpp"
#include "preview_image.hpp"
#include "project_file_publication.hpp"
#include "split_pane.hpp"
#include "ui_layout.hpp"
#include "widget_text.hpp"
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace editor {
  /// @brief Reports whether a project path names a UI layout.
  /// @param name Project-relative path or file name.
  /// @return True for a `.ui.json` file.
  inline bool is_ui_layout(std::string_view name) {
    constexpr std::string_view suffix = ".ui.json";
    return name.size() > suffix.size() && project_file_has_suffix(name, suffix);
  }

  /// @brief Visual editor and preview for one .ui.json layout.
  ///
  /// The document text owned by the caller's tab is authoritative: draw() reparses it after source edits and writes
  /// each visual edit back before returning. The tab owns saving and dirty state.
  class UiPreview {
  public:
    /// @brief Reparses the source on the next draw, after it was edited as text.
    void invalidate() { needs_parse_ = true; }
    /// @brief Reloads the layout's font on the next draw, after a font file changed.
    void refresh_fonts() { reload_font_ = true; }
    /// @brief Draws the canvas and inspector.
    /// @param source Document text; replaced when a visual edit is made.
    /// @param renderer Renderer for the font atlas.
    /// @param root Project root.
    /// @param font_paths Project fonts offered in the font picker.
    /// @return True when `source` changed.
    bool draw(std::string &source, SDL_Renderer *renderer, const std::filesystem::path &root,
              const std::vector<std::string> &font_paths);

  private:
    void select(std::size_t index);
    bool draw_canvas();
    bool draw_inspector(const std::filesystem::path &root, const std::vector<std::string> &font_paths);
    bool draw_font_picker(const std::filesystem::path &root, const std::vector<std::string> &font_paths);
    void add_widget(sdk::ui::Kind kind);

    // The document text is authoritative. Reparse after source edits and write back
    // any visual edit before leaving draw(); the tab owns saving and dirty state.
    sdk::ui::Layout layout_;
    sdk::FontAsset font_;
    PreviewImage font_atlas_;
    std::string font_error_, font_choice_error_;
    bool reload_font_ = true, rebuild_atlas_ = true;
    std::vector<std::size_t> paint_order_;
    std::vector<sdk::ui::WrappedText> wrapped_;
    float zoom_ = 1.f;
    float pan_x_ = 0.f, pan_y_ = 0.f;
    enum class Drag { None, Pan, Widget };
    Drag drag_ = Drag::None;
    int drag_x_ = 0, drag_y_ = 0;
    std::size_t selected_ = std::string::npos;
    SplitState split_{.58f, .58f};
    std::string id_draft_;
    const char *error_ = nullptr;
    bool needs_parse_ = true;
  };
}
