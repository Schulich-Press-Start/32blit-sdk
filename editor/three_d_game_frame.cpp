#include "three_d_game_frame.hpp"

#ifndef __EMSCRIPTEN__
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace editor {
  bool game_frame_rect3d(const view3d::Frame &frame, int game_width, int game_height, ImVec2 &start, ImVec2 &end) {
    if(game_width<=0||game_height<=0||
       !std::isfinite(frame.top.x)||!std::isfinite(frame.top.y)||
       !std::isfinite(frame.size.x)||!std::isfinite(frame.size.y)||
       frame.size.x<=2||frame.size.y<=2) return false;

    // Match the other authoring overlays' screen-space precision limit.
    constexpr double pixel_limit=16777216;
    const double right=double(frame.top.x)+frame.size.x;
    const double bottom=double(frame.top.y)+frame.size.y;
    if(std::abs(double(frame.top.x))>pixel_limit||
       std::abs(double(frame.top.y))>pixel_limit||
       std::abs(right)>pixel_limit||std::abs(bottom)>pixel_limit) return false;
    if(float(right)<=frame.top.x||float(bottom)<=frame.top.y) return false;

    // Fit both dimensions with one scale, retaining the configured game aspect.
    // One pixel of inset keeps the thin stroke visible even at matching aspects.
    const double scale=std::min((double(frame.size.x)-2)/game_width,
                                (double(frame.size.y)-2)/game_height);
    const double width=game_width*scale,height=game_height*scale;
    if(!std::isfinite(width)||!std::isfinite(height)||width<1||height<1) return false;
    const double left=double(frame.top.x)+(frame.size.x-width)*.5;
    const double top=double(frame.top.y)+(frame.size.y-height)*.5;
    const ImVec2 fitted_start{static_cast<float>(left),static_cast<float>(top)};
    const ImVec2 fitted_end{static_cast<float>(left+width),static_cast<float>(top+height)};
    if(fitted_end.x<=fitted_start.x||fitted_end.y<=fitted_start.y) return false;
    start=fitted_start;
    end=fitted_end;
    return true;
  }

  void draw_game_frame3d(ImDrawList *draw, const view3d::Frame &frame, bool enabled,
                         int game_width, int game_height) {
    ImVec2 start,end;
    if(!draw||!enabled||!game_frame_rect3d(frame,game_width,game_height,start,end)) return;
    const ImVec2 image_end{frame.top.x+frame.size.x,frame.top.y+frame.size.y};

    ImVec4 color=ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);
    color.w*=.8f;
    const ImU32 ink=ImGui::GetColorU32(color);
    draw->PushClipRect(frame.top,image_end,true);
    draw->AddRect(start,end,ink,0,0,1.f);

    // Stack storage only; the label describes a guide, not a saved-camera preview.
    // Keep it in the authoring image so tall game frames do not hide the legend.
    const float padding=std::min(8.f,std::min(frame.size.x,frame.size.y)*.1f);
    const float font_size=ImGui::GetFontSize();
    if(std::isfinite(font_size)&&font_size>0&&frame.size.y>=font_size+2*padding) {
      char label[96];
      std::snprintf(label,sizeof(label),"%dx%d aspect guide / authoring camera",
                    game_width,game_height);
      const float wrap=std::max(1.f,frame.size.x-2*padding);
      const ImVec2 text_pos{frame.top.x+padding,frame.top.y+padding};
      const ImVec2 text_size=ImGui::GetFont()->CalcTextSizeA(font_size,FLT_MAX,wrap,label);
      ImVec4 bg=ImGui::GetStyleColorVec4(ImGuiCol_WindowBg);bg.w=.80f;
      draw->AddRectFilled({text_pos.x-4.f,text_pos.y-2.f},{text_pos.x+text_size.x+4.f,text_pos.y+text_size.y+2.f},ImGui::GetColorU32(bg),3.f);
      draw->AddText(ImGui::GetFont(),font_size,text_pos,ink,label,nullptr,wrap);
    }
    draw->PopClipRect();
  }
}
#endif
