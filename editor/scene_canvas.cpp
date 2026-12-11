#include "scene_preview.hpp"

#include <imgui.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <climits>
#include <limits>
#include <cstring>

namespace editor {
  namespace {
    const sdk::SceneComponent *component_on(const sdk::SceneDocument &scene, const sdk::SceneObject &object, uint16_t type) {
      for(auto i = object.first_component; i != sdk::scene_end; i = scene.component(i).next)
        if(scene.component(i).type == type) return &scene.component(i);
      return nullptr;
    }

    const char *field_on(const sdk::SceneDocument &scene, const sdk::SceneComponent *component, uint8_t field) {
      if(component) for(auto i = component->first_field; i != sdk::scene_end; i = scene.field(i).next)
        if(scene.field(i).field == field) return scene.field(i).value;
      return nullptr;
    }

    bool collider_on(const sdk::SceneDocument &scene, const sdk::SceneObject &object,
                     const sdk::SceneObject *prefab, sdk::BoxCollider2D &box) {
      const sdk::ComponentInfo *type = nullptr;
      for(uint16_t id = 0; (type = scene.type(id)); ++id)
        if(std::string_view(type->name) == "BoxCollider2D") break;
      if(!type) return false;
      const auto *local = component_on(scene, object, type->id);
      const auto *inherited = prefab ? component_on(scene, *prefab, type->id) : nullptr;
      if(!local && !inherited) return false;
      const auto load = [&](const char *name, float &value) {
        const auto *field = sdk::find_field(*type, name);
        if(!field || field->type != sdk::FieldType::Float) return false;
        const auto index = static_cast<uint8_t>(field - type->fields);
        const auto *text = field_on(scene, local, index);
        if(!text) text = field_on(scene, inherited, index);
        return (!text || sdk::parse_value(sdk::FieldType::Float, text, &value)) && std::isfinite(value);
      };
      return load("offset_x", box.offset_x) && load("offset_y", box.offset_y) &&
             load("width", box.width) && load("height", box.height) && box.width > 0 && box.height > 0;
    }

    bool camera_on(const sdk::SceneDocument &scene, const sdk::SceneObject &object,
                   const sdk::SceneObject *prefab, bool &clamp, const char *&follow) {
      const sdk::ComponentInfo *type = nullptr;
      for(uint16_t id = 0; (type = scene.type(id)); ++id)
        if(std::string_view(type->name) == "Camera2D") break;
      if(!type) return false;
      const auto *local = component_on(scene, object, type->id);
      const auto *inherited = prefab ? component_on(scene, *prefab, type->id) : nullptr;
      if(!local && !inherited) return false;
      const auto value = [&](const char *name, sdk::FieldType kind) {
        const auto *field = sdk::find_field(*type, name);
        if(!field || field->type != kind) return static_cast<const char *>(nullptr);
        const auto index = static_cast<uint8_t>(field - type->fields);
        const auto *text = field_on(scene, local, index);
        return text ? text : field_on(scene, inherited, index);
      };
      if(const auto *text = value("clamp_to_map", sdk::FieldType::Bool))
        sdk::parse_value(sdk::FieldType::Bool, text, &clamp);
      follow = value("follow", sdk::FieldType::Entity);
      return true;
    }
  }

  void ScenePreview::refresh_markers() {
    markers_dirty_ = false;
    markers_.clear();
    const sdk::ComponentInfo *type = nullptr;
    for(uint16_t id = 0; (type = scene_.type(id)); ++id)
      if(std::string_view(type->name) == "Transform2D") break;
    if(!type) return;
    const auto *x = sdk::find_field(*type, "x"), *y = sdk::find_field(*type, "y");
    if(!x || !y || x->type != sdk::FieldType::Float || y->type != sdk::FieldType::Float) return;
    transform_ = type->id;
    x_field_ = static_cast<uint8_t>(x - type->fields);
    y_field_ = static_cast<uint8_t>(y - type->fields);
    const auto type_named = [&](std::string_view name) {
      const sdk::ComponentInfo *found = nullptr;
      for(uint16_t id = 0; (found = scene_.type(id)); ++id)
        if(name == found->name) break;
      return found;
    };
    const auto *sprite = type_named("Sprite"), *emitter = type_named("ParticleEmitter2D"), *vfx = type_named("Vfx2D");
    std::vector<EffectPlayer> players;
    // Effect players follow their entity across scene edits, keeping their pools; new components get new players.
    const auto keep_player = [&](Marker &marker, bool vfx_kind) {
      const auto found = std::find_if(effect_players_.begin(), effect_players_.end(), [&](const EffectPlayer &player) {
        return player.object == marker.object && player.vfx == vfx_kind;
      });
      marker.effect_player[vfx_kind] = static_cast<uint32_t>(players.size());
      if(found != effect_players_.end()) players.push_back(std::move(*found));
      else {
        players.emplace_back();
        players.back().object = marker.object;
        players.back().vfx = vfx_kind;
      }
    };
    const auto &objects = scene_.objects();
    for(uint32_t i = 0; i < objects.size(); ++i) {
      const auto &object = objects[i];
      if(object.prefab) continue;
      const auto *local = component_on(scene_, object, transform_);
      const auto *base = prefab_for(object);
      const auto *inherited = base ? component_on(scene_, *base, transform_) : nullptr;
      if(!local && !inherited) continue;
      sdk::Transform2D defaults;
      Marker marker{i, defaults.x, defaults.y};
      const auto load = [&](uint8_t field, float &value) {
        auto *text = field_on(scene_, local, field);
        if(!text) text = field_on(scene_, inherited, field);
        if(text) sdk::parse_value(sdk::FieldType::Float, text, &value);
      };
      load(x_field_, marker.x);
      load(y_field_, marker.y);
      // Reads a component's fields, each authored on the entity or else on its prefab; false without the component.
      const auto component = [&](const sdk::ComponentInfo *type, auto read) {
        if(!type) return false;
        const auto *own = component_on(scene_, object, type->id);
        const auto *prefab = base ? component_on(scene_, *base, type->id) : nullptr;
        read([&](const char *name, sdk::FieldType kind, void *value) {
          const auto *field = sdk::find_field(*type, name);
          if(!field || field->type != kind) return;
          const auto index = static_cast<uint8_t>(field - type->fields);
          auto *text = field_on(scene_, own, index);
          if(!text) text = field_on(scene_, prefab, index);
          if(text) sdk::parse_value(kind, text, value);
        });
        return own || prefab;
      };
      component(sprite, [&](auto field) {
        field("asset", sdk::FieldType::Path, marker.sprite.asset);
        field("clip", sdk::FieldType::String, marker.sprite.clip);
        field("offset_x", sdk::FieldType::Float, &marker.sprite.offset_x);
        field("offset_y", sdk::FieldType::Float, &marker.sprite.offset_y);
        field("layer", sdk::FieldType::Int32, &marker.sprite.layer);
        field("flip_x", sdk::FieldType::Bool, &marker.sprite.flip_x);
        field("clip_bottom", sdk::FieldType::Float, &marker.sprite.clip_bottom);
        field("visible", sdk::FieldType::Bool, &marker.sprite.visible);
      });
      if(component(emitter, [&](auto field) {
        field("asset", sdk::FieldType::Path, marker.emitter.asset);
        field("layer", sdk::FieldType::Int32, &marker.emitter.layer);
        field("seed", sdk::FieldType::UInt32, &marker.emitter.seed);
        field("emitting", sdk::FieldType::Bool, &marker.emitter.emitting);
      })) keep_player(marker, false);
      if(component(vfx, [&](auto field) {
        field("asset", sdk::FieldType::Path, marker.vfx.asset);
        field("layer", sdk::FieldType::Int32, &marker.vfx.layer);
        field("playing", sdk::FieldType::Bool, &marker.vfx.playing);
      })) keep_player(marker, true);
      markers_.push_back(marker);
    }
    effect_players_ = std::move(players);
  }

  void ScenePreview::move_marker(uint32_t index, double x, double y) {
    constexpr double limit = std::numeric_limits<float>::max();
    if(std::abs(x) > limit || std::abs(y) > limit) { notice_ = "Position is out of range."; return; }
    const auto marker = std::find_if(markers_.begin(), markers_.end(), [=](const auto &m) { return m.object == index; });
    if(marker == markers_.end()) return;
    const float px = static_cast<float>(x), py = static_cast<float>(y);
    const bool move_x = px != marker->x, move_y = py != marker->y;
    if(!move_x && !move_y) return;
    const auto set = [&](uint8_t field, float value, sdk::SceneError &error) {
      char buf[sdk::max_value_text];
      const int len = sdk::format_value(sdk::FieldType::Float, &value, buf, sizeof(buf));
      if(len < 0) return false;
      const std::string_view text(buf, static_cast<size_t>(len));
      return scene_.edit_field(index, transform_, field, &text, error);
    };
    edit([&](auto &error) { return (!move_x || set(x_field_, px, error)) && (!move_y || set(y_field_, py, error)); });
  }

  void ScenePreview::place_sprite(std::string_view stem, float x, float y) {
    if(stem.size() >= sdk::path_field_size) {
      notice_ = "Sprite.asset path is too long (max " + std::to_string(sdk::path_field_size - 1) + " UTF-8 bytes).";
      return;
    }
    if(!sdk::valid_project_relative_path(stem)) {
      notice_ = "Sprite.asset must be a project-relative path using /.";
      return;
    }
    const sdk::ComponentInfo *sprite = nullptr;
    for(uint16_t id = 0; (sprite = scene_.type(id)); ++id)
      if(std::string_view(sprite->name) == "Sprite") break;
    const auto *transform = scene_.type(transform_);
    const auto *asset = sprite ? sdk::find_field(*sprite, "asset") : nullptr;
    if(!asset || asset->type != sdk::FieldType::Path || !transform || std::string_view(transform->name) != "Transform2D") {
      notice_ = "Placing a sprite requires the built-in Transform2D and Sprite components.";
      return;
    }
    std::string base(stem.substr(stem.find_last_of('/') + 1));
    for(char &c : base) if(!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) c = '_';
    std::string name = base.substr(0, sdk::string_field_size - 1);
    const auto &objects = scene_.objects();
    for(unsigned n = 2; std::any_of(objects.begin(), objects.end(), [&](const auto &object) {
      return !object.prefab && (name == object.key || name == object.name);
    }); ++n) {
      const auto suffix = std::to_string(n);
      name = base.substr(0, sdk::string_field_size - 1 - suffix.size()) + suffix;
    }
    const auto index = static_cast<uint32_t>(objects.size());
    if(edit([&](sdk::SceneError &error) {
      if(!scene_.add_object(name, {}, false, error) || !scene_.edit_component(index, transform_, true, error) ||
         !scene_.edit_component(index, sprite->id, true, error)) return false;
      const auto coordinate = [&](uint8_t field, float value) {
        char buf[sdk::max_value_text];
        const auto n = sdk::format_value(sdk::FieldType::Float, &value, buf, sizeof(buf));
        if(n < 0) return false;
        const std::string_view text(buf, static_cast<size_t>(n));
        return scene_.edit_field(index, transform_, field, &text, error);
      };
      return coordinate(x_field_, x) && coordinate(y_field_, y) &&
        scene_.edit_field(index, sprite->id, static_cast<uint8_t>(asset - sprite->fields), &stem, error);
    })) selected_ = index;
  }

  void ScenePreview::draw_canvas(const std::filesystem::path &root, bool frame_selection, bool frame_screen,
                                 ImGuiKey frame_key, ImGuiKey pan_key) {
    if(!map_only_ && markers_dirty_) refresh_markers();
    const float width = ImGui::GetContentRegionAvail().x;
    const float height = ImGui::GetContentRegionAvail().y;
    const float inset = ImGui::GetFontSize();
    if(width <= 2 * inset || height <= 2 * inset) {
      if(owns_paint_stroke()) finish_paint_stroke();
      return;
    }
    const auto top = ImGui::GetCursorScreenPos();
    const ImVec2 bottom(top.x + width, top.y + height);
    ImGui::InvisibleButton("scene canvas", {width, height},
                           ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle | ImGuiButtonFlags_MouseButtonRight);
    ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
    const bool hovered = ImGui::IsItemHovered();
    const bool active = ImGui::IsItemActive();
    const auto &io = ImGui::GetIO();
    const ImVec2 center(top.x + width * .5f, top.y + height * .5f);
    const auto project = [&](double x, double y) {
      return ImVec2(float(center.x + (x - camera_x_) * zoom_), float(center.y + (y - camera_y_) * zoom_));
    };
    const auto *map = tiles().map();
    const auto map_bounds=map?map->pixel_bounds():blit::Rect{};
    const auto map_size=map_bounds.size();
    const auto logical_project=[&](double x,double y) {const auto p=map?map->logical_to_world_precise({x,y}):blit::MapProjectionPoint{x,y};return project(p.x,p.y);};
    const int world_width = map_only_ && map ? std::max(1, map_size.w) : screen_size_[0];
    const int world_height = map_only_ && map ? std::max(1, map_size.h) : screen_size_[1];
    if(!zoom_ || frame_screen) {
      if(owns_paint_stroke()) finish_paint_stroke();
      camera_x_ = (map_only_&&map?map_bounds.x:0)+world_width*.5;
      camera_y_ = (map_only_&&map?map_bounds.y:0)+world_height*.5;
      zoom_ = std::min((width - 2 * inset) / world_width, (height - 2 * inset) / world_height);
    }
    frame_selection |= !map_only_ && hovered && !io.WantTextInput && ImGui::IsKeyPressed(frame_key, false);
    if(frame_selection) {
      if(owns_paint_stroke()) finish_paint_stroke();
      const auto marker = std::find_if(markers_.begin(), markers_.end(), [&](const auto &m) { return m.object == selected_; });
      if(marker!=markers_.end()) {const auto p=map?map->logical_to_world_precise({marker->x,marker->y}):blit::MapProjectionPoint{marker->x,marker->y};camera_x_=p.x;camera_y_=p.y;}
    }
    const auto mods = SDL_GetModState();
    const bool pan_modifier = !io.WantTextInput && (pan_key == ImGuiMod_Shift ? (mods & KMOD_SHIFT) != 0 :
      pan_key == ImGuiMod_Alt ? (mods & KMOD_ALT) != 0 : ImGui::IsKeyDown(pan_key));
    const bool paint = paint_mode() && !pan_modifier;
    if(active && hovered) {
      if(ImGui::IsMouseClicked(ImGuiMouseButton_Middle)) pan_button_ = ImGuiMouseButton_Middle;
      else if(pan_modifier && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) pan_button_ = ImGuiMouseButton_Left;
    }
    const auto mouse = ImGui::GetMousePos();
    if(!map_only_ && writable_ && show_entities_ && ImGui::BeginDragDropTarget()) {
      if(const auto *payload = ImGui::AcceptDragDropPayload("BLIT_SPRITE_STEM")) {
        double x = camera_x_ + (mouse.x - center.x) / zoom_, y = camera_y_ + (mouse.y - center.y) / zoom_;
        if(map) {const auto logical=map->world_to_logical_precise({x,y});x=logical.x;y=logical.y;}
        if(snap_) { x = std::round(x / grid_size_) * grid_size_; y = std::round(y / grid_size_) * grid_size_; }
        place_sprite({static_cast<const char *>(payload->Data), static_cast<size_t>(payload->DataSize)}, float(x), float(y));
      }
      ImGui::EndDragDropTarget();
    }
    const float radius = inset * .34f;
    const float stroke = std::max(1.0f, inset / 16.0f);
    const bool entities_visible = !map_only_ && show_entities_;
    struct SpriteFrame {
      ImTextureID texture{};
      ImVec2 min, max, uv_min, uv_max;
      blit::Surface *surface=nullptr;blit::Rect source{};bool flip=false;
    };
    const auto sprite_frame = [&](const Marker &m,ImVec2 pos,double logical_x,double logical_y) -> SpriteFrame {
      if(!*m.sprite.asset || !m.sprite.visible) return {};
      const auto &preview = sprite_preview(root, m.sprite.asset);
      const auto &asset = preview.descriptor;
      const auto &image = preview.image;
      const auto clip = *m.sprite.clip ? asset.clips.find(m.sprite.clip) : asset.clips.begin();
      if(!image.texture || (clip == asset.clips.end() && *m.sprite.clip) ||
         image.width % asset.frame_width != 0 || image.height % asset.frame_height != 0) return {};
      const unsigned columns = image.width / asset.frame_width;
      const unsigned cell = clip == asset.clips.end() ? 0 : clip->second.frames.front().cell;
      if(!columns || cell / columns >= image.height / asset.frame_height) return {};
      if(!std::isfinite(m.sprite.clip_bottom) || m.sprite.clip_bottom < 0 || m.sprite.clip_bottom > 1) return {};
      const unsigned visible_height = asset.frame_height -
        static_cast<unsigned>(std::floor(double(asset.frame_height) * m.sprite.clip_bottom));
      if(!visible_height) return {};
      auto origin=pos;
      if(map) {const auto p=sdk::map_sprite_origin(*map,{logical_x,logical_y},{int(asset.frame_width),int(asset.frame_height)});origin=project(p.x,p.y);}
      const double x=origin.x+m.sprite.offset_x*zoom_,y=origin.y+m.sprite.offset_y*zoom_;
      const auto sx = cell % columns * asset.frame_width, sy = cell / columns * asset.frame_height;
      auto u0 = float(sx) / image.width, u1 = float(sx + asset.frame_width) / image.width;
      if(m.sprite.flip_x) std::swap(u0, u1);
      return {reinterpret_cast<ImTextureID>(image.texture.get()),
              {float(x), float(y)}, {float(x + asset.frame_width * zoom_), float(y + visible_height * zoom_)},
              {u0, float(sy) / image.height}, {u1, float(sy + visible_height) / image.height},preview.surface.get(),{int(sx),int(sy),int(asset.frame_width),int(visible_height)},m.sprite.flip_x};
    };
    const auto in_frame = [&](const SpriteFrame &frame) {
      return frame.texture && frame.min.x < bottom.x && frame.max.x > top.x &&
             frame.min.y < bottom.y && frame.max.y > top.y;
    };
    const Marker *hit = nullptr;
    if(entities_visible && hovered && !paint && !pan_modifier && dragging_ == sdk::scene_end) {
      float closest = inset * inset * .55f;
      const Marker *sprite_hit = nullptr;
      for(const auto &m : markers_) {
        const auto pos=logical_project(m.x,m.y);
        const auto frame=sprite_frame(m,pos,m.x,m.y);
        const float dx = mouse.x - pos.x, dy = mouse.y - pos.y;
        const float distance = dx * dx + dy * dy;
        const float selected_handle = radius + 3 * stroke;
        if(m.object == selected_ && distance <= selected_handle * selected_handle) {
          hit = &m;
          break;
        }
        if(frame.texture && mouse.x >= frame.min.x && mouse.x < frame.max.x &&
           mouse.y >= frame.min.y && mouse.y < frame.max.y &&
           (!sprite_hit || m.sprite.layer <= sprite_hit->sprite.layer)) sprite_hit = &m;
        if(!in_frame(frame) && distance < closest) { closest = distance; hit = &m; }
      }
      // A visible editor handle wins over artwork; its larger pick halo does not.
      const float marker_edge = radius + stroke;
      if(sprite_hit && (!hit || (hit->object != selected_ && closest > marker_edge * marker_edge))) hit = sprite_hit;
    }
    if(active && hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !paint && !hit)
      pan_button_ = ImGuiMouseButton_Left;
    if(!active || (pan_button_ >= 0 && !ImGui::IsMouseDown(pan_button_))) pan_button_ = -1;
    const bool panning = pan_button_ >= 0;
    const bool released = ImGui::IsMouseReleased(ImGuiMouseButton_Left);
    if(owns_paint_stroke() && (!paint || panning || io.AppFocusLost || paint_problem() ||
        (!active && !released) || (!ImGui::IsMouseDown(ImGuiMouseButton_Left) && !released)))
      finish_paint_stroke();
    const double mouse_x = camera_x_ + (mouse.x - center.x) / zoom_;
    const double mouse_y = camera_y_ + (mouse.y - center.y) / zoom_;
    const auto view_rect=[&] {return blit::MapProjectionRect{camera_x_-width*.5/zoom_,camera_y_-height*.5/zoom_,width/zoom_,height/zoom_};};
    tiles().set_view(view_rect());
    const bool paint_hovered = paint && hovered && !panning && !io.AppFocusLost;
    paint_input(paint_hovered, paint && !panning, active, released, mouse_x, mouse_y);
    if(owns_paint_stroke()) {
      touch_paint_stroke();
      if(released) finish_paint_stroke();
    }
    if((hovered && pan_modifier) || panning) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
    if(dragging_ == sdk::scene_end) {
      if(panning && !ImGui::IsMouseClicked(pan_button_) && ImGui::IsMouseDragging(pan_button_, 0)) {
        camera_x_ -= io.MouseDelta.x / zoom_;
        camera_y_ -= io.MouseDelta.y / zoom_;
      }
      if(hovered && io.MouseWheel && !panning) {
        if(owns_paint_stroke()) finish_paint_stroke();
        const double next = std::clamp(zoom_ * std::pow(1.25, io.MouseWheel), .005, 64.0);
        camera_x_ += (io.MousePos.x - center.x) * (1 / zoom_ - 1 / next);
        camera_y_ += (io.MousePos.y - center.y) * (1 / zoom_ - 1 / next);
        zoom_ = next;
      }
    }
    auto *draw = ImGui::GetWindowDrawList();
    const auto grid = ImGui::GetColorU32(ImGuiCol_Border, .55f);
    const auto paper = ImGui::GetColorU32(ImGuiCol_WindowBg);
    const auto outline = [&](ImVec2 a, ImVec2 b, ImU32 edge, ImU32 backing) {
      draw->AddRect(a, b, backing, 0, 0, 4 * stroke);
      draw->AddRect(a, b, edge, 0, 0, 2 * stroke);
    };
    const auto label = [&](ImVec2 pos, ImU32 color, const char *text, float wrap = 0.0f) {
      const auto size = ImGui::CalcTextSize(text, nullptr, false, wrap);
      pos.x = std::clamp(pos.x, top.x + stroke, std::max(top.x + stroke, bottom.x - size.x - stroke));
      pos.y = std::clamp(pos.y, top.y + stroke, std::max(top.y + stroke, bottom.y - size.y - stroke));
      draw->AddRectFilled({pos.x - stroke, pos.y - stroke}, {pos.x + size.x + stroke, pos.y + size.y + stroke}, paper);
      draw->AddText(ImGui::GetFont(), inset, pos, color, text, nullptr, wrap);
    };
    const auto visible_marker = [&](ImVec2 p) {
      return p.x >= top.x - radius && p.x <= bottom.x + radius && p.y >= top.y - radius && p.y <= bottom.y + radius;
    };
    draw->PushClipRect(top, bottom, true);
    draw->AddRectFilled(top, bottom, ImGui::GetColorU32(ImGuiCol_MenuBarBg));
    if(hit && !panning) {
      if(!writable_ || scene_.objects()[hit->object].source != 0)
        ImGui::SetTooltip("Read-only entity. Open its source scene to edit it.");
      if(active && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        selected_ = hit->object;
        dragging_ = writable_ && scene_.objects()[selected_].source == 0 ? selected_ : sdk::scene_end;
      }
    }
    const auto delta = ImGui::GetMouseDragDelta();
    const auto marker_world = [&](const Marker &m) {
      double x = m.x, y = m.y;
      if(m.object == dragging_ && (active || released) && (delta.x || delta.y)) {
        if(map) {const auto p=map->logical_to_world_precise({m.x,m.y});const auto logical=map->world_to_logical_precise({p.x+delta.x/zoom_,p.y+delta.y/zoom_});x=logical.x;y=logical.y;}
        else {x+=delta.x/zoom_;y+=delta.y/zoom_;}
        if(snap_) { x = std::round(x / grid_size_) * grid_size_; y = std::round(y / grid_size_) * grid_size_; }
      }
      return std::pair{x, y};
    };
    world_draw_.clear();
    if(map) {
      for(size_t i = 0; i < map->layer_order.size(); ++i) {
        if(!tiles().visible(i)) continue;
        const auto &layer = map->layers.at(map->layer_order[i]);
        world_draw_.push_back({layer.layer, i, &layer});
      }
    }
    // One viewport clock drives every effect; it stands still while effects are hidden or turned off. Effects step
    // in whole 60 Hz frames, so the CPU composite is re-rendered at most 60 times a second however fast the editor draws.
    const bool effects_on = entities_visible && play_effects_;
    const double now_ms = ImGui::GetTime() * 1000;
    if(effects_on && effect_wall_ >= 0) effect_clock_ += std::max(0.0, now_ms - effect_wall_);
    effect_wall_ = now_ms;
    constexpr double effect_frame_ms = 1000.0 / 60;
    const uint64_t effect_frame = uint64_t(effect_clock_ / effect_frame_ms);
    const auto view = view_rect();
    const auto in_view = [&](double x, double y) {
      constexpr double margin = 16;
      return x >= view.x - margin && x < view.x + view.w + margin && y >= view.y - margin && y < view.y + view.h + margin;
    };
    const std::string *effect_problem = nullptr;
    bool effects_shown = false;
    if(entities_visible) {
      for(size_t i = 0; i < markers_.size(); ++i) {
        auto &m = markers_[i];
        const auto [x, y] = marker_world(m);
        m.canvas_pos=logical_project(x,y);
        const auto frame=sprite_frame(m,m.canvas_pos,x,y);
        m.sprite_drawn = in_frame(frame);
        if(m.sprite_drawn) {
          world_draw_.push_back({m.sprite.layer, i, nullptr, frame.texture,
                                 frame.min,frame.max,frame.uv_min,frame.uv_max,frame.surface,frame.source,frame.flip});
        }
        if(effects_on) for(const bool vfx_kind : {false, true}) {
          if(m.effect_player[vfx_kind] == UINT32_MAX) continue;
          const char *asset = vfx_kind ? m.vfx.asset : m.emitter.asset;
          // Like the runtime, a stopped emitter or effect component plays nothing.
          if(!*asset || !(vfx_kind ? m.vfx.playing : m.emitter.emitting)) continue;
          const auto &effect = effect_asset(root, asset);
          if(!effect.error.empty()) {
            if(!effect_problem) effect_problem = &effect.error;
            continue;
          }
          auto &player = effect_players_[m.effect_player[vfx_kind]];
          const uint32_t seed = vfx_kind ? 1 : m.emitter.seed;
          if(player.bound != &effect || player.generation != effect.generation || player.seed != seed || player.asset != asset) {
            player.bound = nullptr;
            if(!player.playback.bind(effect.effect)) continue;
            player.bound = &effect;
            player.generation = effect.generation;
            player.seed = seed;
            player.asset = asset;
            player.start = double(effect_frame) * effect_frame_ms;
            player.frame = UINT64_MAX;
          }
          const auto world = map ? map->logical_to_world_precise({x, y}) : blit::MapProjectionPoint{x, y};
          const blit::Vec2 origin(float(std::floor(world.x)), float(std::floor(world.y)));
          // The editor draws up to twice per effect frame; only a new frame or a moved entity advances the player.
          if(player.frame != effect_frame || player.origin.x != origin.x || player.origin.y != origin.y) {
            player.frame = effect_frame;
            player.origin = origin;
            // Finite effects loop on the effect's own time since this player (re)started.
            const auto elapsed = uint64_t(std::max(0.0, double(effect_frame) * effect_frame_ms - player.start)) % effect.effect.duration_ms;
            player.playback.seek(effect.effect, uint32_t(elapsed), player.origin, seed);
            player.particles_in_view = false;
            player.playback.visit(effect.effect, effect.clips, [&](size_t, unsigned) { player.particles_in_view = true; },
              [&](size_t, const blit::Particle &particle, unsigned) { player.particles_in_view |= in_view(particle.pos.x, particle.pos.y); });
          }
          WorldDraw item{vfx_kind ? m.vfx.layer : m.emitter.layer, i, nullptr};
          item.effect = &player;
          item.part = vfx_kind ? 2 : 1;
          world_draw_.push_back(item);
          effects_shown |= player.particles_in_view || in_view(world.x, world.y);
        }
        if(m.object == dragging_ && released && (delta.x || delta.y)) move_marker(m.object, x, y);
      }
      if(released || !active) dragging_ = sdk::scene_end;
    }
    // Effects in view keep the editor redrawing (animating()); otherwise it stays event-driven.
    if(effects_shown) effects_frame_ = ImGui::GetFrameCount();
    // Draw back to front, preserving authored order within tiles and sprites on ties; an entity's sprite,
    // particle emitter and Vfx2D keep the runtime's order.
    std::sort(world_draw_.begin(), world_draw_.end(), [](const auto &a, const auto &b) {
      if(a.order != b.order) return a.order > b.order;
      if(bool(a.tile) != bool(b.tile)) return a.tile != nullptr;
      if(a.index != b.index) return a.index < b.index;
      return a.part < b.part;
    });
    const auto time=uint32_t(uint64_t(ImGui::GetTime()*1000));
    uint64_t signature=revision_^map_revision();
    const auto hash=[&](uint64_t value) {signature^=value+0x9e3779b97f4a7c15ull+(signature<<6)+(signature>>2);};
    bool effects_drawn = false;
    for(const auto &item:world_draw_) {
      hash(uint32_t(item.order));hash(item.index);hash(reinterpret_cast<uintptr_t>(item.surface));
      uint32_t bits;std::memcpy(&bits,&item.min.x,sizeof(bits));hash(bits);std::memcpy(&bits,&item.min.y,sizeof(bits));hash(bits);
      hash(uint32_t(item.source.x));hash(uint32_t(item.source.y));hash(uint32_t(item.source.w));hash(uint32_t(item.source.h));hash(item.flip);
      hash(item.part);effects_drawn|=item.effect!=nullptr;
    }
    if(effects_drawn) hash(effect_frame);
    // Effects draw with the SDK's own draw. Zoomed in, a run of consecutive effects draws at world resolution into a
    // scratch surface exactly as the runtime draws them (view origin `origin`, scale 1, `touched` collecting the
    // scratch pixels used), then that rectangle is scaled into the composite. Zoomed out they draw at the zoom directly.
    struct Touched { int left = INT_MAX, top = INT_MAX, right = INT_MIN, bottom = INT_MIN; };
    const auto draw_effect = [&](blit::Surface &target, const EffectPlayer &player, blit::Vec2 origin, float scale, Touched *touched) {
      const auto &asset = *player.bound;
      const auto cell_rect = [](const EffectArt &art, unsigned cell) {
        return blit::Rect(int(cell % art.grid.columns * art.grid.width), int(cell / art.grid.columns * art.grid.height),
                          int(art.grid.width), int(art.grid.height));
      };
      // Marks a square of target pixels around a centre; far-off squares are clamped before int conversion.
      const auto touch = [&](float x, float y, float half) {
        const auto edge = [](float value) { return int(std::clamp(value, -1e6f, 1e6f)); };
        touched->left = std::min(touched->left, edge(std::floor(x - half)) - 1);
        touched->top = std::min(touched->top, edge(std::floor(y - half)) - 1);
        touched->right = std::max(touched->right, edge(std::ceil(x + half)) + 2);
        touched->bottom = std::max(touched->bottom, edge(std::ceil(y + half)) + 2);
      };
      player.playback.visit(asset.effect, asset.clips, [&](size_t i, unsigned cell) {
        const auto &art = *asset.layer_art[i];
        const auto &layer = asset.effect.layers[i];
        if(cell >= art.grid.count()) return;
        const float x = (player.origin.x + float(layer.x) - origin.x) * scale, y = (player.origin.y + float(layer.y) - origin.y) * scale;
        if(!touched) {
          tiles().composite_sprite(*art.surface, cell_rect(art, cell), {x, y}, scale, false);
          return;
        }
        if(std::abs(x) > 1e6f || std::abs(y) > 1e6f) return;
        target.blit(art.surface.get(), cell_rect(art, cell), blit::Point(int(x), int(y)));
        touch(x + art.grid.width * .5f, y + art.grid.height * .5f, .5f * float(std::max(art.grid.width, art.grid.height)));
      }, [&](size_t i, const blit::Particle &particle, unsigned cell) {
        const auto &layer = asset.effect.layers[i];
        float half = 0;
        if(layer.disc_count) {
          sdk::detail::draw_particle_discs(target, layer, particle, origin, scale);
          for(unsigned d = 0; d < layer.disc_count; ++d) half = std::max(half, std::floor(particle.size * layer.discs[d].scale) + 1);
        } else {
          const auto &art = *asset.layer_art[i];
          if(cell >= art.grid.count()) return;
          blit::Particle placed = particle;
          placed.pos = blit::Vec2((particle.pos.x - origin.x) * scale, (particle.pos.y - origin.y) * scale);
          placed.size *= scale;
          sdk::detail::draw_particle_sprite(target, *art.surface, cell_rect(art, cell), placed);
          // Half the diagonal covers any rotation.
          half = .71f * particle.size * float(std::max(art.grid.width, art.grid.height)) + 1;
        }
        if(touched) touch(particle.pos.x - origin.x, particle.pos.y - origin.y, half);
      });
    };
    const auto draw_effects = [&](size_t &k) {
      auto *target = tiles().composite_target();
      if(!target) return;
      if(zoom_ < 1) {
        draw_effect(*target, *world_draw_[k].effect, blit::Vec2(float(view.x), float(view.y)), float(zoom_), nullptr);
        return;
      }
      const int ox = int(std::floor(view.x)), oy = int(std::floor(view.y));
      const int w = int(std::ceil(view.w)) + 2, h = int(std::ceil(view.h)) + 2;
      if(!effect_surface_ || effect_surface_->bounds.w < w || effect_surface_->bounds.h < h) {
        const int sw = std::max(w, effect_surface_ ? int(effect_surface_->bounds.w) : 0), sh = std::max(h, effect_surface_ ? int(effect_surface_->bounds.h) : 0);
        effect_pixels_.assign(size_t(sw) * size_t(sh) * 4, 0);
        effect_surface_ = std::make_unique<blit::Surface>(effect_pixels_.data(), blit::PixelFormat::RGBA, blit::Size(sw, sh));
        effect_dirty_ = {};
      }
      auto &scratch = *effect_surface_;
      // Only the rectangle the last pass touched needs clearing.
      for(int y = effect_dirty_.y; y < effect_dirty_.y + effect_dirty_.h; ++y)
        std::fill_n(effect_pixels_.data() + (size_t(y) * scratch.bounds.w + size_t(effect_dirty_.x)) * 4, size_t(effect_dirty_.w) * 4, uint8_t(0));
      scratch.clip = blit::Rect(0, 0, w, h);
      Touched touched;
      for(; k < world_draw_.size() && world_draw_[k].effect; ++k)
        draw_effect(scratch, *world_draw_[k].effect, blit::Vec2(float(ox), float(oy)), 1, &touched);
      --k;
      effect_dirty_ = touched.left < touched.right && touched.top < touched.bottom ?
        scratch.clip.intersection({touched.left, touched.top, touched.right - touched.left, touched.bottom - touched.top}) : blit::Rect{};
      if(effect_dirty_.w <= 0 || effect_dirty_.h <= 0) {
        effect_dirty_ = {};
        return;
      }
      // Nearest-neighbour magnification that skips clear pixels and spans runs of one colour: effects are sparse.
      const auto saved_pen = target->pen;
      const auto clip = target->clip.intersection({0, 0, target->bounds.w, target->bounds.h});
      const auto edge = [&](int world, double start) { return int(std::floor((world - start) * zoom_)); };
      for(int sy = effect_dirty_.y; sy < effect_dirty_.y + effect_dirty_.h; ++sy) {
        const int row_top = std::max(edge(oy + sy, view.y), clip.y), row_bottom = std::min(edge(oy + sy + 1, view.y), clip.y + clip.h);
        if(row_top >= row_bottom) continue;
        const uint8_t *row = effect_pixels_.data() + (size_t(sy) * scratch.bounds.w + size_t(effect_dirty_.x)) * 4;
        for(int sx = 0; sx < effect_dirty_.w;) {
          const uint8_t *pixel = row + size_t(sx) * 4;
          int run = 1;
          while(sx + run < effect_dirty_.w && std::memcmp(pixel, pixel + size_t(run) * 4, 4) == 0) ++run;
          if(pixel[3]) {
            const int from = std::max(edge(ox + effect_dirty_.x + sx, view.x), clip.x);
            const int to = std::min(edge(ox + effect_dirty_.x + sx + run, view.x), clip.x + clip.w);
            if(from < to) {
              target->pen = blit::Pen(pixel[0], pixel[1], pixel[2], pixel[3]);
              for(int y = row_top; y < row_bottom; ++y) target->h_span({from, y}, int16_t(to - from));
            }
          }
          sx += run;
        }
      }
      target->pen = saved_pen;
    };
    // With no tiles or sprites to draw, the background filled above is the whole picture.
    if(world_draw_.empty()) tiles().release_composite();
    else try {
      if(tiles().begin_composite(renderer_,{width,height},view_rect(),float(zoom_),signature,ImGui::GetColorU32(ImGuiCol_MenuBarBg),time)) {
        for(size_t k = 0; k < world_draw_.size(); ++k) {
          const auto &item = world_draw_[k];
          if(item.tile) tiles().composite_layer(item.index,time);
          else if(item.surface) tiles().composite_sprite(*item.surface,item.source,{item.min.x-top.x,item.min.y-top.y},float(zoom_),item.flip);
          else if(item.effect) draw_effects(k);
        }
      }
      tiles().finish_composite(*draw,top,bottom);
    } catch(const std::exception &error) {label({top.x+inset,top.y+inset},ImGui::GetColorU32(ImGuiCol_Text),error.what(),width-2*inset);}
    tiles().draw_property(*draw, shown_tile_property(), show_solid_overlay(), top, bottom, camera_x_, camera_y_, zoom_);
    const auto origin=project(map_only_&&map?map_bounds.x:0,map_only_&&map?map_bounds.y:0);
    const auto bounds=project((map_only_&&map?map_bounds.x:0)+world_width,(map_only_&&map?map_bounds.y:0)+world_height);
    if(show_grid_ && map && (map_only_ || paint_mode()) && map->projection.kind!=blit::MapProjectionKind::Orthogonal) {
      const auto cells=map->visible_cells(view_rect());
      if(std::min(map->projection.cell_width,map->projection.cell_height)*zoom_>=8 && cells.fits_cell_budget(65536)) {
        for(int64_t y=cells.y;y<int64_t(cells.y)+cells.h;++y) for(int64_t x=cells.x;x<int64_t(cells.x)+cells.w;++x) {
          std::array<blit::MapProjectionPoint,6> vertices;const auto count=map->projection.cell_polygon({int32_t(x),int32_t(y)},vertices);ImVec2 points[6];
          for(unsigned i=0;i<count;++i) points[i]=project(vertices[i].x,vertices[i].y);
          draw->AddPolyline(points,int(count),grid,ImDrawFlags_Closed,1);
        }
      } else label({top.x+inset,bottom.y-inset*2},ImGui::GetColorU32(ImGuiCol_TextDisabled),"Cell grid hidden at this zoom");
    } else if(show_grid_) {
      const bool tile_grid=map && (map_only_ || paint_mode());
      double step_x=tile_grid?map->projection.cell_width:grid_size_,step_y=tile_grid?map->projection.cell_height:grid_size_;
      while(step_x*zoom_<inset) step_x*=2;while(step_y*zoom_<inset) step_y*=2;
      const auto phase=[&](double camera,float dimension,double step) {const double offset=std::fmod(camera-dimension*.5/zoom_,step);return float((offset<0?-offset:step-offset)*zoom_);};
      const double origin_x=tile_grid?map->projection.origin.x:0,origin_y=tile_grid?map->projection.origin.y:0;
      for(float x=top.x+phase(camera_x_-origin_x,width,step_x);x<bottom.x;x+=float(step_x*zoom_)) draw->AddLine({x,top.y},{x,bottom.y},grid);
      for(float y=top.y+phase(camera_y_-origin_y,height,step_y);y<bottom.y;y+=float(step_y*zoom_)) draw->AddLine({top.x,y},{bottom.x,y},grid);
    }
    if(paint_hovered) draw_brush_preview(*draw, top, bottom, mouse_x, mouse_y);
    std::optional<ImVec2> selected_pos;
    float selected_radius = radius;
    if(entities_visible) {
      for(const auto &m : markers_) {
        const auto pos = m.canvas_pos;
        const bool drawn = m.sprite_drawn;
        if(m.object == selected_) {
          selected_pos = pos;
          selected_radius = drawn ? 2 * stroke : radius;
        } else if(!drawn && visible_marker(pos)) {
          const bool editable = writable_ && scene_.objects()[m.object].source == 0;
          draw->AddCircleFilled(pos, radius + stroke, paper, 12);
          draw->AddCircleFilled(pos, radius, ImGui::GetColorU32(editable ? ImGuiCol_Text : ImGuiCol_TextDisabled), 12);
        }
      }
    }

    // Draw guides and selection last: overlapping artwork must not cover them.
    const auto guide = ImGui::GetColorU32(ImGuiCol_CheckMark);
    outline(origin, bounds, guide, paper);
    if(origin.x >= top.x && origin.y >= top.y && origin.x < bottom.x && origin.y < bottom.y) {
      char dimensions[32];
      std::snprintf(dimensions, sizeof(dimensions), "%d x %d", world_width, world_height);
      label({origin.x + 4 * stroke, origin.y + 3 * stroke}, guide, dimensions);
    }
    if(!map_only_ && show_entities_ && selected_ < scene_.objects().size()) {
      const auto &objects = scene_.objects();
      const auto &object = objects[selected_];
      bool clamp = true;
      const char *follow = nullptr;
      if(!object.prefab && camera_on(scene_, object, prefab_for(object), clamp, follow)) {
        auto target = markers_.end();
        if(follow && *follow == '@') {
          const std::string_view key(follow + 1);
          target = std::find_if(markers_.begin(), markers_.end(), [&](const auto &marker) {
            return objects[marker.object].key == key;
          });
        }
        if(target == markers_.end()) target = std::find_if(markers_.begin(), markers_.end(), [&](const auto &marker) {
          return marker.object == selected_;
        });
        if(target != markers_.end()) {
          const auto projected=map?map->logical_to_world_precise({target->x,target->y}):blit::MapProjectionPoint{target->x,target->y};
          const auto axis=[&](double coordinate,int extent,int origin,int map_extent) {
            const double offset=std::floor(double(coordinate)-extent*.5);
            return clamp && map_extent>0?std::clamp(offset,double(origin),double(origin)+std::max(0,map_extent-extent)):offset;
          };
          const double x=axis(projected.x,world_width,map_bounds.x,map_size.w),y=axis(projected.y,world_height,map_bounds.y,map_size.h);
          const auto a = project(x, y), b = project(x + world_width, y + world_height);
          if(a.x < bottom.x && b.x > top.x && a.y < bottom.y && b.y > top.y) {
            const auto color = IM_COL32(83, 195, 248, 255);
            outline(a, b, color, paper);
            if(visible_marker(a)) label({a.x + 4 * stroke, a.y + 3 * stroke}, color, "Camera2D");
          }
        }
      }
    }
    if(selected_pos) {
      const auto pos = *selected_pos;
      const auto &object = scene_.objects()[selected_];
      sdk::BoxCollider2D box;
      if(collider_on(scene_, object, prefab_for(object), box)) {
        const auto marker=std::find_if(markers_.begin(),markers_.end(),[&](const auto &m) {return m.object==selected_;});
        if(marker!=markers_.end()) {
          const auto [x,y]=marker_world(*marker);
          const ImVec2 points[]{logical_project(x+box.offset_x,y+box.offset_y),logical_project(x+box.offset_x+box.width,y+box.offset_y),logical_project(x+box.offset_x+box.width,y+box.offset_y+box.height),logical_project(x+box.offset_x,y+box.offset_y+box.height)};
          draw->AddPolyline(points,4,IM_COL32_BLACK,ImDrawFlags_Closed,4*stroke);
          draw->AddPolyline(points,4,IM_COL32(233,151,55,255),ImDrawFlags_Closed,2*stroke);
        }
      }
      if(visible_marker(pos)) {
        draw->AddCircleFilled(pos, selected_radius, guide, 12);
        draw->AddCircle(pos, radius + 3 * stroke, paper, 12, 3 * stroke);
        draw->AddCircle(pos, radius + 3 * stroke, guide, 12, stroke);
        label({pos.x + inset * .7f, pos.y - inset * .5f}, guide, *object.name ? object.name : object.key);
      }
    }
    if(!tiles().error().empty())
      label({top.x + inset, top.y + inset}, ImGui::GetColorU32(ImGuiCol_Text), tiles().error().c_str(), width - 2 * inset);
    else if(!map_only_ && (!show_entities_ || markers_.empty()))
      label({top.x + inset, top.y + inset}, ImGui::GetColorU32(ImGuiCol_TextDisabled),
            show_entities_ ? "No entities with Transform2D" : "Entities hidden in Layers");
    else if(effect_problem)
      label({top.x + inset, top.y + inset}, ImGui::GetColorU32(ImGuiCol_Text), effect_problem->c_str(), width - 2 * inset);
    if(show_route_) {
      const auto error_color = IM_COL32(255, 100, 100, 255);
      const auto route_color = IM_COL32(87, 232, 255, 255);
      const ImVec2 status(top.x + inset, bottom.y - 2 * inset);
      if(!can_validate_route()) {
        label(status, ImGui::GetColorU32(ImGuiCol_Text),
              "Route validation needs a finite bounded map (<=4,194,304 logical cells) with 'path' tags.", width - 2 * inset);
      } else {
        refresh_route();
        const double tile=std::min(map->projection.cell_width,map->projection.cell_height);
        const auto cell_pos=[&](blit::Point cell,double offset) {
          const auto p=offset==.5?map->projection.cell_center_precise({cell.x,cell.y}):map->projection.cell_to_world_precise(cell.x+offset,cell.y+offset);return project(p.x,p.y);
        };
        char text[256];
        if(route_issue_.message) {
          const auto cell = route_issue_.cell;
          if(cell.x>=map->bounds.x && cell.y>=map->bounds.y && int64_t(cell.x)<int64_t(map->bounds.x)+map->bounds.w && int64_t(cell.y)<int64_t(map->bounds.y)+map->bounds.h) {
            std::array<blit::MapProjectionPoint,6> vertices;const auto count=map->projection.cell_polygon({cell.x,cell.y},vertices);ImVec2 points[6];
            for(unsigned i=0;i<count;++i) points[i]=project(vertices[i].x,vertices[i].y);
            draw->AddConvexPolyFilled(points,int(count),IM_COL32(255,70,70,80));draw->AddPolyline(points,int(count),error_color,ImDrawFlags_Closed,2*stroke);
            std::snprintf(text, sizeof(text), "Route (%d, %d): %s", cell.x, cell.y, route_issue_.message);
          } else std::snprintf(text, sizeof(text), "Route: %s", route_issue_.message);
        } else {
          const float spacing = float(tile * zoom_);
          for(size_t i = 1; i < route_cells_.size(); ++i) {
            const auto a = cell_pos(route_cells_[i - 1], .5), b = cell_pos(route_cells_[i], .5);
            if(std::max(a.x, b.x) < top.x || std::min(a.x, b.x) > bottom.x ||
               std::max(a.y, b.y) < top.y || std::min(a.y, b.y) > bottom.y) continue;
            const float length=std::hypot(b.x-a.x,b.y-a.y);if(length<=0) continue;
            const float dx=(b.x-a.x)/length,dy=(b.y-a.y)/length;
            const ImVec2 tip(a.x+(b.x-a.x)*.68f,a.y+(b.y-a.y)*.68f);
            const float head=std::min(length*.24f,inset*.6f);
            draw->AddLine(a, b, IM_COL32_BLACK, 4 * stroke);
            draw->AddLine(a, b, route_color, 2 * stroke);
            if(head >= stroke)
              draw->AddTriangleFilled(tip, {tip.x - head * (dx + dy), tip.y - head * (dy - dx)},
                                      {tip.x - head * (dx - dy), tip.y - head * (dy + dx)}, route_color);
          }
          std::snprintf(text, sizeof(text), "Route valid: %zu cells, spawn to goal.", route_cells_.size());
        }
        label(status, ImGui::GetColorU32(ImGuiCol_Text), text, width - 2 * inset);
      }
    }
    draw->PopClipRect();
    draw->AddRect(top, bottom, ImGui::GetColorU32(ImGuiCol_Border));
  }
}
