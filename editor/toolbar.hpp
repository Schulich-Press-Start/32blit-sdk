#pragma once
#include <algorithm>
#include <cmath>
#include <imgui.h>
#include <string_view>
#include <string>
#include <misc/cpp/imgui_stdlib.h>
// ImGuiSelectableFlags_SpanAvailWidth, as ImGui::MenuItem uses.
#include <imgui_internal.h>
#include <array>
#include <initializer_list>
#include <iterator>
#include <cstddef>
#include <unordered_map>
#include <cstdarg>
#include "layout_math.hpp"
namespace editor {
/// @brief Bounded integer value shown as ImGui's slider: drag to change it in real time, Ctrl+click to type a number.
/// @param id ImGui ID of the slider.
/// @param value Value edited in place.
/// @param minimum Smallest allowed value.
/// @param maximum Largest allowed value.
/// @param format printf-style display format.
/// @return True on each frame the value changes.
inline bool slider_field(const char *id, int &value, int minimum, int maximum, const char *format = "%d") {
  return ImGui::SliderInt(id, &value, minimum, maximum, format, ImGuiSliderFlags_AlwaysClamp);
}
/// @brief Bounded floating-point value shown as ImGui's slider. See the integer overload.
/// @param id ImGui ID of the slider.
/// @param value Value edited in place.
/// @param minimum Smallest allowed value.
/// @param maximum Largest allowed value.
/// @param format printf-style display format.
/// @return True on each frame the value changes.
inline bool slider_field(const char *id, float &value, float minimum, float maximum, const char *format = "%.3f") {
  return ImGui::SliderFloat(id, &value, minimum, maximum, format, ImGuiSliderFlags_AlwaysClamp);
}
/// @brief Continues a compact action row only when the next control fits; otherwise it starts on a new line.
///
/// All measures use the current font and style, so narrow docks and DPI changes wrap naturally.
/// @param label Text of the next control, as it will be measured for a button.
/// @param extra_width Extra pixels the next control needs beyond a button with that label.
inline void toolbar_next(const char *label, float extra_width=0) {
  const auto &style=ImGui::GetStyle();
  const float width=ImGui::CalcTextSize(label).x+style.FramePadding.x*2+extra_width;
  const float right=ImGui::GetWindowPos().x+ImGui::GetWindowContentRegionMax().x;
  if(ImGui::GetItemRectMax().x+style.ItemSpacing.x+width<=right) ImGui::SameLine();
}
/// @brief Greyed explanatory text, like ImGui::TextDisabled(), wrapped at the panel's right edge instead of clipped.
/// @param format printf-style format.
inline void wrapped_hint(const char *format, ...) IM_FMTARGS(1);
inline void wrapped_hint(const char *format, ...) {
  ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
  va_list args;
  va_start(args, format);
  ImGui::TextWrappedV(format, args);
  va_end(args);
  ImGui::PopStyleColor();
}
/// @brief Tooltip of the previous item, like ImGui::SetItemTooltip(), but wrapped and placed by tooltip_position(), so it
/// never covers the item or the rows beside it.
/// @param format printf-style format.
inline void item_tooltip(const char *format, ...) IM_FMTARGS(1);
inline void item_tooltip(const char *format, ...) {
  if(!ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) return;
  const char *begin, *end;
  va_list args;
  va_start(args, format);
  ImFormatStringToTempBufferV(&begin, &end, format, args);
  va_end(args);
  const std::string text(begin, end);
  // Measured before the window opens, so the tooltip is in its final place on its first frame.
  const auto *view = ImGui::GetMainViewport();
  const auto &style = ImGui::GetStyle();
  const float wrap = std::min(ImGui::GetFontSize() * 32.0f, view->WorkSize.x * 0.8f);
  const ImVec2 measured = ImGui::CalcTextSize(text.data(), text.data() + text.size(), false, wrap);
  const ImVec2 item_min = ImGui::GetItemRectMin(), item_max = ImGui::GetItemRectMax();
  const ImVec2 pane = ImGui::GetWindowPos(), pane_size = ImGui::GetWindowSize();
  const auto at = tooltip_position({item_min.x, item_min.y, item_max.x, item_max.y},
    {pane.x, pane.y, pane.x + pane_size.x, pane.y + pane_size.y},
    {measured.x + style.WindowPadding.x * 2.0f, measured.y + style.WindowPadding.y * 2.0f},
    {view->WorkPos.x, view->WorkPos.y, view->WorkPos.x + view->WorkSize.x, view->WorkPos.y + view->WorkSize.y},
    style.ItemSpacing.y);
  // The tooltip's own text must not use up a width already set for the next widget, as field_label() does.
  const ImGuiNextItemData next_item = GImGui->NextItemData;
  ImGui::SetNextWindowPos({at.x, at.y});
  if(!ImGui::BeginTooltip()) return;
  ImGui::PushTextWrapPos(style.WindowPadding.x + wrap);
  ImGui::TextUnformatted(text.data(), text.data() + text.size());
  ImGui::PopTextWrapPos();
  ImGui::EndTooltip();
  GImGui->NextItemData = next_item;
}
/// @brief Text that fits a width: the text itself, or a copy shortened in the middle.
/// @param text Text to show.
/// @param width Available width in pixels.
/// @param buffer Holds the shortened copy; must outlive the result.
/// @return `text` when it fits, otherwise `buffer`'s text. Show the full text in a tooltip when they differ.
inline const char *fit_text(const char *text, float width, std::string &buffer) {
  const auto fits = [width](std::string_view shown) { return ImGui::CalcTextSize(shown.data(), shown.data() + shown.size()).x <= width; };
  if(fits(text)) return text;
  buffer = shorten_middle(text, fits);
  return buffer.c_str();
}
/// @brief ImGui::BeginCombo() for a file path or another long value: cut in the middle, in full on hover.
/// @param label ImGui label of the box.
/// @param value Current value, drawn in the box.
/// @param flags ImGui combo flags.
/// @return True while the list is open; then call ImGui::EndCombo().
inline bool begin_value_combo(const char *label, const char *value, ImGuiComboFlags flags = 0) {
  std::string buffer;
  const float width = ImGui::CalcItemWidth() - ImGui::GetFrameHeight() - ImGui::GetStyle().FramePadding.x * 2.0f;
  const char *shown = fit_text(value, width, buffer);
  const bool open = ImGui::BeginCombo(label, shown, flags);
  if(!open && shown != value) item_tooltip("%s", value);
  return open;
}
/// @brief Width for the next labelled widget so its right-hand label stays inside narrow panels.
///
/// Wide panels keep ImGui's usual 65% of the row; narrow ones shrink the widget instead of clipping the label.
/// @param label Label drawn to the right of the widget; text after "##" is not shown and not measured.
/// @param trailing Extra pixels needed after the label on the same row, such as a following button.
/// @return Width to pass to ImGui::SetNextItemWidth(), never less than four font sizes.
inline float labelled_item_width(const char *label, float trailing = 0.0f) {
  const float available = ImGui::GetContentRegionAvail().x;
  const float reserve = ImGui::CalcTextSize(label, nullptr, true).x + ImGui::GetStyle().ItemInnerSpacing.x + trailing;
  return std::max(ImGui::GetFontSize() * 4, std::min(available * .65f, available - reserve));
}
/// @brief Label of an inspector field: to the left of its value in a wide pane, above it in a narrow one.
///
/// Leaves the cursor where the value goes and sets the next widget's width to the rest of the row. The label stays the
/// last item, so an item_tooltip() right after this call describes it.
/// @param label Text of the label.
/// @param trailing_width Width to leave free after the value, such as for a reset button.
/// @param changed True when the value is set here rather than inherited or a default; the label is then drawn brighter.
inline void field_label(const char *label, float trailing_width = 0.0f, bool changed = false) {
  const float column = label_column_width(ImGui::GetContentRegionAvail().x,
    ImGui::CalcTextSize(label).x + ImGui::GetStyle().ItemSpacing.x, ImGui::GetFontSize());
  const float start = ImGui::GetCursorPosX();
  if(column > 0.0f) ImGui::AlignTextToFramePadding();
  ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(changed ? ImGuiCol_Text : ImGuiCol_TextDisabled));
  ImGui::TextUnformatted(label);
  ImGui::PopStyleColor();
  if(column > 0.0f) {
    ImGui::SameLine();
    ImGui::SetCursorPosX(start + column);
  }
  ImGui::SetNextItemWidth(std::max(1.0f, ImGui::GetContentRegionAvail().x - trailing_width));
}
/// @brief Places a group of compact buttons against the right edge of the current toolbar row.
///
/// Call before the group's first button, then precede each later button with toolbar_next(). The group continues the
/// row when it fits after the last item; otherwise it starts a new line, still right-aligned. A group wider than the
/// whole row starts at the left edge and toolbar_next() wraps its buttons, so controls never overlap.
/// @param labels Labels of the group's buttons, in order.
inline void toolbar_right(std::initializer_list<const char *> labels) {
  const auto &style=ImGui::GetStyle();
  float width=0;
  for(const char *label:labels) width+=ImGui::CalcTextSize(label,nullptr,true).x+style.FramePadding.x*2;
  if(labels.size()>1) width+=style.ItemSpacing.x*float(labels.size()-1);
  const float right=ImGui::GetWindowPos().x+ImGui::GetWindowContentRegionMax().x;
  if(ImGui::GetItemRectMax().x+style.ItemSpacing.x+width<=right) ImGui::SameLine();
  const ImVec2 cursor=ImGui::GetCursorScreenPos();
  ImGui::SetCursorScreenPos({std::max(cursor.x,right-width),cursor.y});
}
/// @brief Text colour for a warning, readable on the current theme's panels.
/// @return Orange on dark themes and a darker amber on light ones.
inline ImU32 warning_text_color() {
  const ImVec4 panel=ImGui::GetStyleColorVec4(ImGuiCol_WindowBg);
  return panel.x+panel.y+panel.z>1.5f?IM_COL32(150,85,0,255):IM_COL32(255,180,100,255);
}
/// @brief One message for viewport_notices().
struct ViewportNotice {
  /// @brief Message; empty messages are skipped.
  std::string_view text;
  /// @brief Draw in the warning colour.
  bool error=false;
};
/// @brief Draws status messages over the bottom-right corner of a viewport without taking layout space.
///
/// Call after the viewport is drawn. Because nothing is added to the layout, a message appearing or clearing never
/// moves or resizes the viewport. Messages are wrapped to at most half the viewport (and 30 font sizes) and stacked
/// upward from the corner in the given order, each on a translucent plate like the viewport's other legends.
/// @param min Top-left corner of the viewport in screen pixels.
/// @param max Bottom-right corner of the free area in screen pixels; raise it to keep a bottom legend visible.
/// @param notices Messages from top to bottom.
inline void viewport_notices(ImVec2 min,ImVec2 max,std::initializer_list<ViewportNotice> notices) {
  const float inset=8.0f,pad_x=4.0f,pad_y=2.0f;
  const float wrap=std::min(ImGui::GetFontSize()*30.0f,(max.x-min.x)*.5f-inset-pad_x*2);
  if(wrap<=0.0f || max.y-min.y<=inset) return;
  auto &draw=*ImGui::GetWindowDrawList();
  draw.PushClipRect(min,max,true);
  ImVec4 plate=ImGui::GetStyleColorVec4(ImGuiCol_WindowBg);plate.w=.85f;
  float bottom=max.y-inset;
  for(auto notice=std::rbegin(notices);notice!=std::rend(notices);++notice) {
    if(notice->text.empty()) continue;
    const char *begin=notice->text.data(),*end=begin+notice->text.size();
    const ImVec2 size=ImGui::CalcTextSize(begin,end,false,wrap);
    const ImVec2 at(max.x-inset-pad_x-size.x,bottom-pad_y-size.y);
    draw.AddRectFilled({at.x-pad_x,at.y-pad_y},{at.x+size.x+pad_x,at.y+size.y+pad_y},ImGui::GetColorU32(plate),3.0f);
    const ImU32 ink=notice->error?warning_text_color():ImGui::GetColorU32(ImGuiCol_Text);
    draw.AddText(ImGui::GetFont(),ImGui::GetFontSize(),at,ink,begin,end,wrap);
    bottom=at.y-pad_y-ImGui::GetStyle().ItemSpacing.y;
  }
  draw.PopClipRect();
}
/// @brief Compact button with reduced vertical frame padding.
/// @param label Button text.
/// @param width Button width in pixels; 0 sizes it to the label.
/// @return True on the frame the button is clicked.
inline bool compact_button(const char *label, float width = 0.0f) {
  const auto &style = ImGui::GetStyle();
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(style.FramePadding.x, style.FramePadding.y * 0.5f));
  const bool clicked = ImGui::Button(label, ImVec2(width, 0.0f));
  ImGui::PopStyleVar();
  return clicked;
}
/// @brief Side of a square compact button: the height compact_button() gives a one-line label.
inline float compact_square_size() { return ImGui::GetFontSize() + ImGui::GetStyle().FramePadding.y; }
/// @brief Draws a cross at the centre of the previous item.
///
/// A text "x" sits on the text baseline and reads low inside a button; the cross is drawn in the exact middle of
/// the frame instead, with the same equal margin on every side.
inline void draw_item_cross() {
  const ImVec2 min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
  const float length = std::floor(ImGui::GetFontSize() * 0.5f);
  const PixelSpan x = centered_pixel_span(min.x, max.x, length), y = centered_pixel_span(min.y, max.y, length);
  auto *draw = ImGui::GetWindowDrawList();
  const ImU32 color = ImGui::GetColorU32(ImGuiCol_Text);
  // AddLine adds half a pixel to every point itself, so pass pixel corners rather than the spans' pixel centres.
  const float x0 = x.first - 0.5f, x1 = x.last - 0.5f, y0 = y.first - 0.5f, y1 = y.last - 0.5f;
  draw->AddLine({x0, y0}, {x1, y1}, color);
  draw->AddLine({x0, y1}, {x1, y0}, color);
}
/// @brief Square compact button that removes an item, showing a cross.
/// @param id ImGui ID of the button; nothing is shown as text.
/// @return True on the frame the button is clicked.
inline bool remove_button(const char *id) {
  const bool clicked = compact_button(id, compact_square_size());
  draw_item_cross();
  return clicked;
}
/// @brief Compact toggle button for one mode; the current choice is drawn in the pressed colour.
/// @param label Button text.
/// @param active True when this choice is the current mode.
/// @return True on the frame the button is clicked.
inline bool mode_button(const char *label, bool active) {
  if(active) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
  const bool clicked = compact_button(label);
  if(active) ImGui::PopStyleColor();
  return clicked;
}
/// @brief Matches list text against a filter box, ignoring the case of ASCII letters.
/// @param text Text of the list entry.
/// @param filter Text typed in the filter box.
/// @return True when the filter is empty or occurs in the text.
inline bool matches_filter(std::string_view text, std::string_view filter) {
  const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c; };
  return std::search(text.begin(), text.end(), filter.begin(), filter.end(),
                     [&](char a, char b) { return lower(a) == lower(b); }) != text.end() || filter.empty();
}
/// @brief Filter box sized to its text, growing as the user types and never wider than the remaining row.
///
/// The placeholder is "Filter", so an empty box stays small. Every list filter uses this so they share one size rule.
/// @param id ImGui ID of the input.
/// @param text Filter text, edited in place.
/// @return True on the frame the text changes.
inline bool filter_input(const char *id, std::string &text) {
  const auto &style = ImGui::GetStyle();
  const char *hint = "Filter";
  const std::string_view shown = text.empty() ? std::string_view(hint) : std::string_view(text);
  const float content = ImGui::CalcTextSize(shown.data(), shown.data() + shown.size()).x;
  const float width = filter_box_width(content, style.FramePadding.x, ImGui::GetFontSize(), ImGui::GetContentRegionAvail().x);
  ImGui::SetNextItemWidth(width);
  // As tall as compact_button(), so the box lines up with the Sort button beside it.
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(style.FramePadding.x, style.FramePadding.y * 0.5f));
  const bool changed = ImGui::InputTextWithHint(id, hint, &text);
  ImGui::PopStyleVar();
  return changed;
}
/// @brief Draft colours for color_edit_button, keyed by the button's ImGui ID.
///
/// Holds only the colour being edited in an open picker; it is discarded when the picker closes without Apply.
inline std::unordered_map<ImGuiID, std::array<float, 4>> &color_drafts() {
  static std::unordered_map<ImGuiID, std::array<float, 4>> drafts;
  return drafts;
}
/// @brief Top-left corner for a picker opened from a swatch, keeping the rows above the swatch visible.
///
/// Below the swatch when the picker fits there, otherwise to the swatch's left and centred on it; failing both,
/// the nearest on-screen position below the swatch.
/// @param swatch_min Top-left corner of the swatch.
/// @param swatch_max Bottom-right corner of the swatch.
/// @param size Size of the picker window.
/// @param screen_min Top-left corner of the usable screen area.
/// @param screen_max Bottom-right corner of the usable screen area.
/// @param gap Space left between the swatch and the picker.
/// @return The picker's top-left corner, inside the screen area when the picker fits on screen at all.
inline ImVec2 picker_position(ImVec2 swatch_min, ImVec2 swatch_max, ImVec2 size, ImVec2 screen_min, ImVec2 screen_max, float gap) {
  const auto fit = [](float value, float low, float high) { return std::max(low, std::min(value, high)); };
  if(swatch_max.y + gap + size.y <= screen_max.y) return {fit(swatch_min.x, screen_min.x, screen_max.x - size.x), swatch_max.y + gap};
  const float centred = fit((swatch_min.y + swatch_max.y - size.y) * 0.5f, screen_min.y, screen_max.y - size.y);
  if(swatch_min.x - gap - size.x >= screen_min.x) return {swatch_min.x - gap - size.x, centred};
  return {fit(swatch_min.x, screen_min.x, screen_max.x - size.x), fit(swatch_max.y + gap, screen_min.y, screen_max.y - size.y)};
}
/// @brief Colour swatch that opens a picker with Apply and Cancel.
///
/// The picker edits a draft. Apply writes it into `value` and returns true once, so the caller records one Undo step.
/// Cancel, Escape, or clicking away discards the draft.
/// @tparam N Channel count: 3 for RGB, 4 for RGBA.
/// @param id ImGui ID of the swatch.
/// @param value Colour channels in [0, 1], updated only on Apply.
/// @param title Optional first line of the picker naming what is being edited, such as "Terrain color: Grass". With
/// a title the picker also opens at picker_position() rather than at the mouse, so the rows above the swatch, which
/// say what is being edited, stay visible.
/// @return True on the frame Apply commits.
template <std::size_t N>
inline bool color_edit_button(const char *id, float (&value)[N], const char *title = nullptr) {
  static_assert(N == 3 || N == 4, "color_edit_button takes RGB or RGBA");
  const std::string popup = std::string(id) + "##color picker";
  auto &draft = color_drafts()[ImGui::GetID(id)];
  if(ImGui::ColorButton(id, ImVec4(value[0], value[1], value[2], N == 4 ? value[3] : 1.0f))) {
    for(std::size_t i = 0; i < N; ++i) draft[i] = value[i];
    ImGui::OpenPopup(popup.c_str());
  }
  const ImVec2 swatch_min = ImGui::GetItemRectMin(), swatch_max = ImGui::GetItemRectMax();
  bool applied = false;
  if(ImGui::BeginPopup(popup.c_str())) {
    if(title) {
      // Placed every frame from the window's current size, which is only known once its contents have been laid out.
      const auto *screen = ImGui::GetMainViewport();
      const ImVec2 screen_max(screen->WorkPos.x + screen->WorkSize.x, screen->WorkPos.y + screen->WorkSize.y);
      ImGui::SetWindowPos(picker_position(swatch_min, swatch_max, ImGui::GetWindowSize(), screen->WorkPos, screen_max,
                                          ImGui::GetStyle().ItemSpacing.y));
      ImGui::TextUnformatted(title);
      ImGui::Separator();
    }
    if constexpr (N == 4) ImGui::ColorPicker4("##picker", draft.data(), ImGuiColorEditFlags_AlphaBar);
    else ImGui::ColorPicker3("##picker", draft.data());
    if(ImGui::Button("Apply")) {
      for(std::size_t i = 0; i < N; ++i) value[i] = draft[i];
      applied = true;
      ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if(ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
  }
  return applied;
}
/// @brief Packs a 0xRRGGBB colour, as stored in project files, for ImGui drawing.
/// @param rgb Colour with red in bits 16 to 23.
/// @param alpha Opacity, 0 to 255.
/// @return The colour in ImGui's packed format.
inline ImU32 rgb_color(uint32_t rgb, int alpha = 255) {
  return IM_COL32((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255, alpha);
}
/// @brief List or menu entry led by a small colour chip, so named colours can be told apart before one is chosen.
///
/// Behaves like a menu item: the highlight spans the row, and a click closes the popup or menu it sits in.
/// A colour with zero alpha draws an empty outlined chip, for an entry without a colour such as "No terrain".
/// @param label Text after the chip; also the entry's ImGui ID, so push a unique ID around repeated labels.
/// @param color Chip colour.
/// @param selected True to highlight the entry as the current choice.
/// @return True on the frame the entry is clicked.
inline bool color_chip_selectable(const char *label, ImU32 color, bool selected = false) {
  const float font = ImGui::GetFontSize(), chip = std::floor(font * 0.75f), gap = ImGui::GetStyle().ItemInnerSpacing.x;
  const float text = ImGui::CalcTextSize(label).x;
  const ImVec2 pos = ImGui::GetCursorScreenPos();
  ImGui::PushID(label);
  // Like ImGui::MenuItem: lay out the chip and text width, highlight the whole row, then draw the content on top.
  const bool clicked = ImGui::Selectable("", selected, ImGuiSelectableFlags_SpanAvailWidth, {chip + gap + text, font});
  ImGui::PopID();
  auto &draw = *ImGui::GetWindowDrawList();
  const ImVec2 a(pos.x, pos.y + std::floor((font - chip) * 0.5f)), b(a.x + chip, a.y + chip);
  if(color & IM_COL32_A_MASK) draw.AddRectFilled(a, b, color);
  draw.AddRect(a, b, ImGui::GetColorU32(ImGuiCol_Border));
  draw.AddText({pos.x + chip + gap, pos.y}, ImGui::GetColorU32(ImGuiCol_Text), label);
  return clicked;
}
/// @brief Horizontal frame padding that centres short text in an input box without changing its width or position.
/// @param frame_width Width of the input box in pixels.
/// @param text Text the box shows.
/// @return Padding to push as the box's FramePadding.x; at least the style's own padding.
inline float centered_input_padding(float frame_width,std::string_view text) {
  const auto &style=ImGui::GetStyle();
  const float text_width=text.empty()?0.0f:ImGui::CalcTextSize(text.data(),text.data()+text.size()).x;
  const float inner_width=std::max(0.0f,frame_width-2.0f*style.FramePadding.x);
  return style.FramePadding.x+std::max(0.0f,(inner_width-text_width)*.5f);
}
/// @brief Small reset button, drawn as a counterclockwise arrow, for removing a local field override.
///
/// Drawn with lines rather than a font glyph so it looks the same with every font.
/// @param id ImGui ID of the button.
/// @return True on the frame the button is clicked.
inline bool reset_icon_button(const char *id) {
  const float size=ImGui::GetFrameHeight();
  const bool clicked=ImGui::InvisibleButton(id,{size,size});
  const bool hovered=ImGui::IsItemHovered();
  const ImVec2 min=ImGui::GetItemRectMin(),max=ImGui::GetItemRectMax();
  auto &draw=*ImGui::GetWindowDrawList();
  const auto &style=ImGui::GetStyle();
  if(hovered) draw.AddRectFilled(min,max,ImGui::GetColorU32(ImGuiCol_FrameBgHovered),style.FrameRounding);
  const ImVec2 center((min.x+max.x)*.5f,(min.y+max.y)*.5f);
  const float radius=size*.24f,pi=3.14159265f;
  // Screen y grows downward, so decreasing the angle runs counterclockwise. The arc ends at `end`,
  // and the arrowhead there points along the direction of travel.
  const float end=pi*.25f,start=pi*1.75f;
  const ImU32 color=ImGui::GetColorU32(hovered?ImGuiCol_Text:ImGuiCol_TextDisabled);
  draw.PathClear();draw.PathArcTo(center,radius,end,start,24);draw.PathStroke(color,ImDrawFlags_None,1.5f);
  const ImVec2 at(center.x+std::cos(end)*radius,center.y+std::sin(end)*radius);
  const ImVec2 travel(std::sin(end),-std::cos(end)),normal(std::cos(end),std::sin(end));
  const float length=size*.22f,width=size*.14f;
  const ImVec2 tip(at.x+travel.x*length,at.y+travel.y*length);
  const ImVec2 base(at.x-travel.x*length*.35f,at.y-travel.y*length*.35f);
  draw.AddTriangleFilled(tip,{base.x+normal.x*width,base.y+normal.y*width},{base.x-normal.x*width,base.y-normal.y*width},color);
  return clicked;
}
/// @brief Selectable row whose label is drawn as literal text, so '#' and '%' in user names show as typed.
/// @param id ImGui ID of the row, independent of the label.
/// @param label Text drawn in the row, clipped to it.
/// @param selected Draw the row as selected.
/// @param label_offset Pixels between the row's left edge and the label.
/// @param row_height Row height in pixels; 0 uses the text line height.
/// @param draw_background False to keep hover and selection backgrounds transparent, for rows that draw their own.
/// @return True on the frame the row is clicked.
inline bool literal_selectable(const char *id,const char *label,bool selected,float label_offset=0.0f,float row_height=0.0f,bool draw_background=true) {
  const auto position=ImGui::GetCursorScreenPos();
  const float height=row_height>0.0f?row_height:ImGui::GetTextLineHeight();
  if(!draw_background) {
    const ImVec4 transparent(0,0,0,0);
    ImGui::PushStyleColor(ImGuiCol_Header,transparent);
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered,transparent);
    ImGui::PushStyleColor(ImGuiCol_HeaderActive,transparent);
  }
  const bool clicked=ImGui::Selectable(id,selected,0,{0,height});
  if(!draw_background) ImGui::PopStyleColor(3);
  auto &draw=*ImGui::GetWindowDrawList();draw.PushClipRect(ImGui::GetItemRectMin(),ImGui::GetItemRectMax(),true);
  // Glyphs sit low in their line box, so raise the label by 5% of the font size to look centred in the row.
  const float text_y=position.y+std::max(0.0f,(height-ImGui::GetTextLineHeight())*.5f)-ImGui::GetFontSize()*.05f;
  draw.AddText(ImVec2(position.x+label_offset,text_y),ImGui::GetColorU32(ImGuiCol_Text),label);draw.PopClipRect();return clicked;
}
/// @brief Height of one row in the editor's lists, a little taller than a frame so rows are easy to click.
/// @return Row height in pixels for the current font.
inline float editor_list_row_height() {return ImGui::GetFrameHeight()*1.25f;}
/// @brief The "+" button at the end of a tab bar. Call between BeginTabBar() and EndTabBar().
/// @param tooltip Tooltip shown while the button is hovered.
/// @return True on the frame the button is clicked.
inline bool trailing_add_tab_button(const char *tooltip) {
  const bool clicked=ImGui::TabItemButton("+",ImGuiTabItemFlags_Trailing);
  item_tooltip("%s",tooltip);
  return clicked;
}
/// @brief Paints the hover or selection background of a row that the caller draws itself.
///
/// Call before drawing the row's items, at the row's start; nothing is drawn when the row is neither hovered nor
/// selected.
/// @param selected Paint the selection colour when not hovered.
/// @param height Row height in pixels.
inline void selectable_row_background(bool selected,float height) {
  const ImVec2 min=ImGui::GetCursorScreenPos();
  const float content_right=ImGui::GetWindowPos().x+ImGui::GetWindowContentRegionMax().x;
  const ImVec2 max(std::min(content_right,min.x+ImGui::GetContentRegionAvail().x),min.y+height);
  if(max.x<=min.x) return;
  const bool hovered=ImGui::IsMouseHoveringRect(min,max);
  if(!selected && !hovered) return;
  const auto color=ImGui::GetColorU32(hovered?ImGuiCol_HeaderHovered:ImGuiCol_Header);
  ImGui::GetWindowDrawList()->AddRectFilled(min,max,color,ImGui::GetStyle().FrameRounding);
}
/// @brief Tree node row with a literal label (no printf formatting of the label).
/// @param id ImGui ID of the node.
/// @param label Text shown.
/// @param flags ImGui tree node flags.
/// @return True while the node is open; then call ImGui::TreePop() unless NoTreePushOnOpen is set.
inline bool disclosure_tree_row(const char *id,std::string_view label,ImGuiTreeNodeFlags flags) {
  return ImGui::TreeNodeEx(id,flags,"%.*s",static_cast<int>(label.size()),label.data());
}
/// @brief Header of one collapsible inspector section, on a band in the chrome colour so sections stand apart.
/// @param id ImGui ID of the section.
/// @param label Text shown, drawn literally.
/// @return True while the section is open; then call ImGui::TreePop() after its contents.
inline bool section_header(const char *id,std::string_view label) {
  ImGui::PushStyleColor(ImGuiCol_Header,ImGui::GetStyleColorVec4(ImGuiCol_FrameBg));
  ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize,0.0f);
  const bool open=disclosure_tree_row(id,label,ImGuiTreeNodeFlags_Framed|ImGuiTreeNodeFlags_AllowOverlap);
  ImGui::PopStyleVar();
  ImGui::PopStyleColor();
  return open;
}
/// @brief Cross at the right end of a section_header() that removes the section. Call while the header is the last item.
/// @param id ImGui ID of the button.
/// @param tooltip Names what is removed.
/// @return True on the frame the button is clicked.
inline bool section_remove_button(const char *id,const char *tooltip) {
  const float size=ImGui::GetFrameHeight();
  const ImVec2 corner(ImGui::GetItemRectMax().x-size,ImGui::GetItemRectMin().y);
  ImGui::SameLine();
  ImGui::SetCursorScreenPos(corner);
  // No frame until hovered, like reset_icon_button(), but a real button so the keyboard reaches it.
  ImGui::PushStyleColor(ImGuiCol_Button,ImVec4(0,0,0,0));
  ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize,0.0f);
  const bool clicked=ImGui::Button(id,{size,size});
  ImGui::PopStyleVar();
  ImGui::PopStyleColor();
  draw_item_cross();
  item_tooltip("%s",tooltip);
  return clicked;
}
/// @brief Tree node drawn as a section separator: a line with the label set into it.
/// @param id ImGui ID of the node.
/// @param label Text set into the line.
/// @param flags ImGui tree node flags.
/// @return True while the node is open; then call ImGui::TreePop() unless NoTreePushOnOpen is set.
inline bool disclosure_separator_row(const char *id,std::string_view label,ImGuiTreeNodeFlags flags) {
  const bool open=ImGui::TreeNodeEx(id,flags,"");
  const ImVec2 min=ImGui::GetItemRectMin(),max=ImGui::GetItemRectMax();
  const ImVec2 text_size=ImGui::CalcTextSize(label.data(),label.data()+label.size());
  const auto &style=ImGui::GetStyle();
  const float text_x=min.x+ImGui::GetTreeNodeToLabelSpacing()+style.ItemSpacing.x*2.0f;
  const float line_y=std::floor((min.y+max.y)*.5f);
  const float left_end=text_x-style.ItemSpacing.x;
  const float right_start=text_x+text_size.x+style.ItemSpacing.x;
  const ImU32 line=ImGui::GetColorU32(ImGuiCol_Separator);
  auto &draw=*ImGui::GetWindowDrawList();
  draw.AddLine({min.x+ImGui::GetTreeNodeToLabelSpacing(),line_y},{left_end,line_y},line);
  draw.AddLine({right_start,line_y},{max.x,line_y},line);
  draw.AddText({text_x,(min.y+max.y-text_size.y)*.5f},ImGui::GetColorU32(ImGuiCol_Text),label.data(),label.data()+label.size());
  return open;
}

}
