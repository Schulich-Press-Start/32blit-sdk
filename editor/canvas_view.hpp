#pragma once

#include <imgui.h>
#include <algorithm>
#include <cmath>

/// @file canvas_view.hpp
/// Zoom and pan shared by the editor's 2D canvases: the UI layout editor, the 2D scene viewport and the VFX preview.
///
/// A view keeps the content point shown at the canvas centre and a zoom relative to a base scale the canvas supplies
/// each frame (its fit scale, or 1 for an absolute zoom). Resizing a pane therefore keeps the same content point
/// centred. The arithmetic is free of ImGui state so it can be tested directly; the input helpers read ImGui's mouse.

namespace editor {
  /// @brief Wheel zoom rule of one canvas.
  struct CanvasZoom {
    /// @brief Zoom factor per wheel notch.
    double step;
    /// @brief Smallest zoom, relative to the base scale.
    double min;
    /// @brief Largest zoom, relative to the base scale.
    double max;
  };

  /// @brief Navigation state of one 2D canvas.
  class CanvasView {
  public:
    /// @brief Content point at the canvas centre.
    double x = 0, y = 0;
    /// @brief Zoom relative to the base scale; 0 until the view is first fitted.
    double zoom = 0;

    /// @brief Reports whether the view has been fitted since it was created or reset.
    bool fitted() const { return zoom > 0; }
    /// @brief Forgets the zoom, so the canvas fits its content on its next frame.
    void reset() { zoom = 0; }
    /// @brief Sets this frame's canvas placement. Call before any transform, zoom or pan in a frame.
    /// @param centre Screen position of the canvas centre.
    /// @param base Screen pixels per content unit at zoom 1.
    void place(ImVec2 centre, double base) {
      centre_ = centre;
      base_ = base;
    }
    /// @brief Centres a content point at a given scale.
    /// @param content_x Content x shown at the canvas centre.
    /// @param content_y Content y shown at the canvas centre.
    /// @param scale Screen pixels per content unit; the zoom becomes `scale` over the base scale.
    void fit(double content_x, double content_y, double scale) {
      x = content_x;
      y = content_y;
      zoom = scale / base_;
    }
    /// @brief Screen pixels per content unit this frame.
    double scale() const { return base_ * zoom; }
    /// @brief Screen position of a content point.
    ImVec2 to_screen(double content_x, double content_y) const {
      return {float(centre_.x + (content_x - x) * scale()), float(centre_.y + (content_y - y) * scale())};
    }
    /// @brief Content x under a screen x.
    double content_x(float screen_x) const { return x + (screen_x - centre_.x) / scale(); }
    /// @brief Content y under a screen y.
    double content_y(float screen_y) const { return y + (screen_y - centre_.y) / scale(); }
    /// @brief Moves the content with the mouse by a screen displacement.
    void pan_by(ImVec2 delta) {
      x -= delta.x / scale();
      y -= delta.y / scale();
    }
    /// @brief Zooms by `notches` steps, clamped by the rule, keeping the content point under `cursor` fixed.
    void zoom_at(ImVec2 cursor, double notches, const CanvasZoom &rule) {
      const double before = scale();
      zoom = std::clamp(zoom * std::pow(rule.step, notches), rule.min, rule.max);
      const double after = scale();
      x += (cursor.x - centre_.x) * (1 / before - 1 / after);
      y += (cursor.y - centre_.y) * (1 / before - 1 / after);
    }

    /// @brief Makes the last ImGui item own the vertical wheel, so the pane under the canvas does not scroll.
    static void claim_wheel() { ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY); }
    /// @brief Zooms at the mouse by this frame's wheel notches.
    /// @param allowed True when the canvas is hovered and nothing else uses the wheel this frame.
    /// @return True when the view zoomed.
    bool wheel(bool allowed, const CanvasZoom &rule) {
      const auto &io = ImGui::GetIO();
      if(!allowed || io.MouseWheel == 0.f) return false;
      zoom_at(io.MousePos, io.MouseWheel, rule);
      return true;
    }
    /// @brief Starts a pan on a middle click, or on a left click while `modifier` is held.
    /// @param pressed True when the click landed on the canvas item (it is active and hovered).
    /// @param modifier True when left-dragging pans this frame.
    void start_pan_on_click(bool pressed, bool modifier = false) {
      if(!pressed) return;
      if(ImGui::IsMouseClicked(ImGuiMouseButton_Middle)) pan_button_ = ImGuiMouseButton_Middle;
      else if(modifier && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) pan_button_ = ImGuiMouseButton_Left;
    }
    /// @brief Starts a pan dragged with `button`.
    void start_pan(ImGuiMouseButton button) { pan_button_ = button; }
    /// @brief Reports whether a pan button is held.
    bool panning() const { return pan_button_ >= 0; }
    /// @brief Ends a pan whose button is up or whose canvas lost the press. Call once a frame after the canvas item.
    /// @param active True when the canvas item is active.
    /// @return True when this frame's mouse delta belongs to the pan: frames after the click while the button is
    /// held, and the frame it is released, so the content ends exactly under the cursor.
    bool follow_pan(bool active) {
      if(pan_button_ < 0) return false;
      const bool held = active && ImGui::IsMouseDown(pan_button_);
      const bool moves = (held && !ImGui::IsMouseClicked(pan_button_)) || ImGui::IsMouseReleased(pan_button_);
      if(!held) pan_button_ = -1;
      return moves;
    }

  private:
    ImVec2 centre_{};
    double base_ = 1;
    int pan_button_ = -1;
  };
}
