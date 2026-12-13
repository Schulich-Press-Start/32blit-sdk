#pragma once
#include "three_d_view_math.hpp"
#include <algorithm>
#include <array>

namespace editor {
/// @brief State of the corner view-orientation gizmo between frames.
struct OrientationGizmo3D {
    /// A press on the gizmo is held; it has moved past the drag threshold.
    bool dragging=false, moved=false;
    /// Axis end pressed (0..2 positive X/Y/Z, 3..5 negative), or -1.
    int axis=-1;
    /// Pointer position when the press began.
    ImVec2 start{};
    /// View angles when the press began, restored on Escape.
    float yaw=0,pitch=0;
};
/// @brief What the orientation gizmo did this frame.
struct OrientationResult3D {
    /// The gizmo owns the mouse, so the view must ignore it; the view angles below should be applied.
    bool captured=false,changed=false;
    /// New view angles in radians.
    float yaw=0,pitch=0;
};
/// @brief Draws the axis gizmo in the view's top-right corner: drag to orbit, click an axis to look along it.
///
/// Only the authoring camera changes; the saved camera and objects are untouched. Views smaller than 120 pixels draw
/// nothing.
/// @param draw Target draw list.
/// @param frame Current view.
/// @param yaw Current view yaw in radians.
/// @param pitch Current view pitch in radians.
/// @param state Persistent gizmo state.
/// @return This frame's result.
inline OrientationResult3D draw_orientation3d(ImDrawList *draw,const view3d::Frame &frame,float yaw,float pitch,OrientationGizmo3D &state) {
    OrientationResult3D result{false,false,yaw,pitch};
    if(!draw||frame.size.x<120||frame.size.y<120) {state.dragging=false;return result;}
    const ImVec2 center{frame.top.x+frame.size.x-42,frame.top.y+42};
    const ImVec2 low{center.x-34,center.y-34},high{center.x+34,center.y+34};
    const auto &io=ImGui::GetIO();
    const bool hovered=ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)&&ImGui::IsMouseHoveringRect(low,high);
    // Idle gizmo is dimmed so it reads as a corner aid, not scene content; hover or drag restores full strength.
    const float alpha=hovered||state.dragging?1.0f:.3f;
    const auto basis=view3d::camera_basis(frame.camera);
    const auto forward=basis.forward,right=basis.right,up=basis.up;
    struct End {int axis;ImVec2 point;float depth;};
    std::array<End,6> ends{};
    for(int i=0;i<6;++i) {
        view3d::Vec axis{};const float sign=i<3?1.f:-1.f;
        if(i%3==0) axis.x=sign;else if(i%3==1) axis.y=sign;else axis.z=sign;
        ends[i]={i,{center.x+view3d::dot(axis,right)*24,center.y-view3d::dot(axis,up)*24},view3d::dot(axis,forward)};
    }
    int hit=-1;float nearest=100;
    if(hovered) for(const auto &end:ends) {
        const float dx=io.MousePos.x-end.point.x,dy=io.MousePos.y-end.point.y;
        if(dx*dx+dy*dy<nearest) {nearest=dx*dx+dy*dy;hit=end.axis;}
    }
    if(hovered&&ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        state.dragging=true;state.moved=false;state.axis=hit;state.start=io.MousePos;state.yaw=yaw;state.pitch=pitch;
    }
    if(state.dragging) {
        result.captured=true;
        const float dx=io.MousePos.x-state.start.x,dy=io.MousePos.y-state.start.y;
        if(dx*dx+dy*dy>io.MouseDragThreshold*io.MouseDragThreshold) state.moved=true;
        if(io.AppFocusLost||ImGui::IsKeyPressed(ImGuiKey_Escape)) {state.dragging=false;result.changed=true;result.yaw=state.yaw;result.pitch=state.pitch;}
        else if(ImGui::IsMouseDown(ImGuiMouseButton_Left)&&state.moved) {
            result.yaw=state.yaw-dx*.008f;result.pitch=std::clamp(state.pitch+dy*.008f,-1.55f,1.55f);result.changed=true;
        } else if(ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
            if(!state.moved&&state.axis>=0) {
                constexpr float pi=3.14159265359f;
                const int axis=state.axis%3;const bool positive=state.axis<3;
                result.yaw=axis==0?(positive?pi*.5f:-pi*.5f):axis==2?(positive?0:pi):0;
                result.pitch=axis==1?(positive?pi*.5f:-pi*.5f):0;
                result.changed=true;
            }
            state.dragging=false;
        }
    } else result.captured=hovered&&ImGui::IsMouseDown(ImGuiMouseButton_Left);
    std::sort(ends.begin(),ends.end(),[](const End &a,const End &b){return a.depth>b.depth;});
    const ImU32 colors[]{IM_COL32(235,85,75,255),IM_COL32(95,205,115,255),IM_COL32(95,145,235,255)};
    const auto fade=[alpha](ImU32 c){return (c&0x00ffffffu)|(ImU32(alpha*float(c>>24))<<24);};
    draw->PushClipRect(frame.top,{frame.top.x+frame.size.x,frame.top.y+frame.size.y},true);
    auto *font=ImGui::GetFont();
    const float font_size=std::min(12.f,ImGui::GetFontSize());
    for(const auto &end:ends) {
        const int axis=end.axis%3;const bool positive=end.axis<3;
        const ImU32 color=fade(positive?colors[axis]:((colors[axis]&0x00ffffffu)|0x99000000u));
        draw->AddLine(center,end.point,color,positive?1.5f:1.f);
        draw->AddCircleFilled(end.point,hit==end.axis?8.f:7.f,color,20);
        const char *name=axis==0?(positive?"X":"-X"):axis==1?(positive?"Y":"-Y"):(positive?"Z":"-Z");
        const auto extent=font->CalcTextSizeA(font_size,100.f,0,name);
        draw->AddText(font,font_size,{end.point.x-extent.x*.5f,end.point.y-extent.y*.5f},fade(IM_COL32(20,25,30,255)),name);
    }
    draw->PopClipRect();
    if(hovered) {ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);ImGui::SetTooltip("Drag: orbit view. Click X/Y/Z: side, top/bottom, front/back.\nAuthoring camera only; saved camera and objects are unchanged.");}
    return result;
}
}
