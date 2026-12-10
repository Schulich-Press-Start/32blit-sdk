#include "tileset_assets.hpp"
#include "asset_folders.hpp"
#include "frame_timing_controls.hpp"
#include "windows_png_picker.hpp"

#include "toolbar.hpp"
#include <imgui.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <fstream>
#include <stdexcept>
#include <cstdio>
#include <string_view>
#include <misc/cpp/imgui_stdlib.h>

namespace editor {
  namespace {
    namespace fs = std::filesystem;
    using Json = nlohmann::json;
    constexpr int asset_limit = 16 * 1024 * 1024;
    constexpr std::string_view descriptor_suffix = ".tileset.json";
    void same_line_if_fits(const char *label) {
      const auto &style = ImGui::GetStyle();
      const float width = ImGui::CalcTextSize(label).x + 2 * style.FramePadding.x;
      if(ImGui::GetItemRectMax().x + style.ItemSpacing.x + width <=
         ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x) ImGui::SameLine();
    }

    // The Wang slot a point in a tile (fractions 0..1) selects for the set's kind, or -1 for the Mixed center.
    int terrain_slot_at(sdk::TerrainKind kind, float fx, float fy) {
      switch(kind) {
        case sdk::TerrainKind::Corner: return fx < .5f ? (fy < .5f ? 7 : 5) : (fy < .5f ? 1 : 3);
        case sdk::TerrainKind::Edge:
          if(fy < fx && fy < 1 - fx) return 0;
          if(fy > fx && fy > 1 - fx) return 4;
          return fx < .5f ? 6 : 2;
        case sdk::TerrainKind::Mixed: {
          static constexpr int grid[3][3] = {{7, 0, 1}, {6, -1, 2}, {5, 4, 3}};
          return grid[std::clamp(int(fy * 3), 0, 2)][std::clamp(int(fx * 3), 0, 2)];
        }
      }
      return -1;
    }

    // Corner sets use quadrants, Edge sets triangles to the center, Mixed sets a 3x3 grid.
    void draw_terrain_zone(ImDrawList &draw, sdk::TerrainKind kind, int slot, ImVec2 a, ImVec2 b, ImU32 color, bool outline = false) {
      const ImVec2 c((a.x + b.x) * .5f, (a.y + b.y) * .5f);
      if(kind == sdk::TerrainKind::Edge) {
        const ImVec2 tl = a, tr(b.x, a.y), br = b, bl(a.x, b.y);
        const ImVec2 corners[4][2] = {{tl, tr}, {tr, br}, {br, bl}, {bl, tl}};
        if(slot % 2 || slot < 0 || slot > 6) return;
        const auto &edge = corners[slot / 2];
        if(outline) draw.AddTriangle(edge[0], edge[1], c, color, 2);
        else draw.AddTriangleFilled(edge[0], edge[1], c, color);
        return;
      }
      ImVec2 min, max;
      if(kind == sdk::TerrainKind::Corner) {
        min = {slot == 1 || slot == 3 ? c.x : a.x, slot == 3 || slot == 5 ? c.y : a.y};
        max = {slot == 1 || slot == 3 ? b.x : c.x, slot == 3 || slot == 5 ? b.y : c.y};
      } else {
        static constexpr int column[8] = {1, 2, 2, 2, 1, 0, 0, 0}, row[8] = {0, 0, 1, 2, 2, 2, 1, 0};
        if(slot < 0 || slot > 7) return;
        const float w = (b.x - a.x) / 3, h = (b.y - a.y) / 3;
        min = {a.x + column[slot] * w, a.y + row[slot] * h};
        max = {min.x + w, min.y + h};
      }
      if(outline) draw.AddRect(min, max, color, 0, 0, 2);
      else draw.AddRectFilled(min, max, color);
    }

    ImU32 terrain_color(const sdk::TerrainSet &set, uint8_t id, int alpha) {
      unsigned rgb = 0x3c3c3c;
      if(id && id <= set.colors.size()) std::sscanf(set.colors[id - 1].color.c_str(), "#%x", &rgb);
      return IM_COL32((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255, alpha);
    }

    // Like Tiled: a light fill keeps the art readable, and an inset outline in the
    // terrain's color traces each region, skipping edges shared with the same color.
    void draw_terrain_tags(ImDrawList &draw, const sdk::TerrainSet &set, const std::array<uint8_t, 8> &colors, ImVec2 a, ImVec2 b) {
      const float width = b.x - a.x, height = b.y - a.y, inset = std::clamp(width / 24, 1.f, 3.f);
      for(unsigned slot = 0; slot < 8; ++slot) {
        if(!colors[slot]) continue;
        const auto shape = terrain_zone_shape(set.kind, slot);
        if(!shape.count) continue;
        ImVec2 points[4];
        for(unsigned i = 0; i < shape.count; ++i) points[i] = {a.x + shape.points[i][0] * width, a.y + shape.points[i][1] * height};
        draw.AddConvexPolyFilled(points, int(shape.count), terrain_color(set, colors[slot], 70));
        const auto outlined = [&](unsigned edge) { return terrain_zone_outlined(shape, edge % shape.count, colors, slot); };
        for(unsigned edge = 0; edge < shape.count; ++edge) {
          if(!outlined(edge)) continue;
          ImVec2 from = points[edge], to = points[(edge + 1) % shape.count];
          const float dx = to.x - from.x, dy = to.y - from.y, length = std::sqrt(dx * dx + dy * dy);
          if(length <= 2 * inset) continue;
          // Shift inward (clockwise points, y down), and stop short where another outline meets this one.
          const ImVec2 along(dx / length * inset, dy / length * inset), inward(-along.y, along.x);
          from = {from.x + inward.x, from.y + inward.y};
          to = {to.x + inward.x, to.y + inward.y};
          if(outlined(edge + shape.count - 1)) from = {from.x + along.x, from.y + along.y};
          if(outlined(edge + 1)) to = {to.x - along.x, to.y - along.y};
          draw.AddLine(from, to, terrain_color(set, colors[slot], 255), 2);
        }
      }
    }


    fs::path relative_path(std::string_view name) {
      if(name.empty() || name.find('\0') != name.npos || name.find(':') != name.npos)
        throw std::runtime_error("Expected a project-relative path.");
      const auto path = fs::u8path(name);
      if(path.has_root_path()) throw std::runtime_error("Expected a project-relative path.");
      for(const auto &part : path)
        if(part == "..") throw std::runtime_error("Path cannot contain '..'.");
      return path.lexically_normal();
    }

    fs::path project_path(const fs::path &root, const fs::path &relative) {
      const auto path = root / relative;
      const auto canonical = fs::weakly_canonical(path);
      const auto parent = fs::weakly_canonical(path.parent_path());
      const auto inside = [&](const fs::path &candidate) {
        const auto mismatch = std::mismatch(root.begin(), root.end(), candidate.begin(), candidate.end());
        return mismatch.first == root.end();
      };
      if(!inside(parent) || !inside(canonical)) throw std::runtime_error("Path must stay within the project.");
      return path;
    }

    std::string descriptor_path(std::string_view name) {
      auto path = relative_path(name).generic_u8string();
      if(path.size() <= descriptor_suffix.size() ||
         path.compare(path.size() - descriptor_suffix.size(), descriptor_suffix.size(), descriptor_suffix) != 0)
        throw std::runtime_error("Expected a .tileset.json descriptor path.");
      return path;
    }

    bool is_png(const fs::path &path) {
      auto ext = path.extension().u8string();
      for(auto &c : ext) if(c >= 'A' && c <= 'Z') c += 'a' - 'A';
      return ext == ".png";
    }

    template<class Buffer>
    Buffer read_asset(const fs::path &path) {
      std::ifstream in(path, std::ios::binary | std::ios::ate);
      const auto size = in.tellg();
      if(size <= 0 || size > asset_limit) throw std::runtime_error("Cannot read " + path.filename().u8string());
      Buffer bytes;
      bytes.resize(static_cast<size_t>(size));
      if(!in.seekg(0).read(reinterpret_cast<char *>(bytes.data()), static_cast<std::streamsize>(size)))
        throw std::runtime_error("Cannot read " + path.filename().u8string());
      return bytes;
    }

    int tile_count(const PreviewImage &image, int size) {
      return blit::atlas_tile_count(image.width, image.height, size);
    }

    int check_atlas(const PreviewImage &image, int size) {
      const int count = tile_count(image, size);
      if(!count) throw std::runtime_error("Atlas dimensions must contain whole square cells of the selected size.");
      return count;
    }

    void check_atlas_assignments(const sdk::TilesetDescriptor &descriptor, int count) {
      for(const auto &[name,refs]:descriptor.properties)
        for(const auto ref:refs) if(ref>blit::TileRef(count)) throw std::runtime_error("Atlas does not contain all tiles with properties.");
      if(!sdk::tile_animations_fit_atlas(descriptor.animations, count))
        throw std::runtime_error("A tile animation uses a cell outside the PNG atlas.");
      if(!sdk::terrain_tiles_fit_atlas(descriptor.terrains, count))
        throw std::runtime_error("A terrain tag or representative cell is outside the PNG atlas.");
    }

    std::vector<uint8_t> read_png(const fs::path &path) {
      if(!is_png(path)) throw std::runtime_error("The tileset image must be a PNG.");
      return read_asset<std::vector<uint8_t>>(path);
    }

    PreviewImage decode_preview(SDL_Renderer *renderer, const std::vector<uint8_t> &bytes, int size,
                                std::string_view transparent = {}) {
      PreviewImage image;
      const auto error = image.load_png(renderer, bytes, transparent);
      if(!error.empty()) throw std::runtime_error(error);
      check_atlas(image, size);
      return image;
    }

    PreviewImage load_preview(SDL_Renderer *renderer, const fs::path &path, int size, std::string_view transparent = {}) {
      return decode_preview(renderer, read_png(path), size, transparent);
    }

    void write_asset(const fs::path &path, std::string_view bytes, const std::string *original = nullptr) {
      const bool png = is_png(path);
      auto directory = path;
      directory += ".editor-save";
      if(!fs::create_directory(directory))
        throw std::runtime_error(png ? "PNG copy staging directory already exists." : "Tileset save staging directory already exists.");
      const auto staged = directory / path.filename();
      struct Cleanup {
        const fs::path &file, &directory;
        ~Cleanup() { std::error_code error; fs::remove(file, error); fs::remove(directory, error); }
      } cleanup{staged, directory};
      std::ofstream out(staged, std::ios::binary);
      out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
      out.close();
      if(!out) throw std::runtime_error(png ? "Could not write staged PNG." : "Could not write staged tileset.");
      if(original) {
        if(read_asset<std::string>(path) != *original) throw std::runtime_error("Tileset changed on disk; reopen before editing.");
        fs::rename(staged, path);
      } else if(!fs::copy_file(staged, path)) {
        throw std::runtime_error(png ? "Could not copy PNG without overwriting." : "Tileset descriptor already exists.");
      }
    }
  }

  TilesetAssets::TilesetAssets(SDL_Renderer *renderer, const fs::path &root)
    : renderer_(renderer), root_(root.empty() ? root : fs::weakly_canonical(root)) {}

  void TilesetAssets::open(const std::string &path) {
    try {
      const auto name = descriptor_path(path);
      auto [it, inserted] = tabs_.try_emplace(name);
      if(inserted || !it->second.loaded) load(it->first, it->second);
      pending_tab_ = name;
      error_.clear();
    } catch(const std::exception &error) { error_ = error.what(); }
  }

  void TilesetAssets::load(const std::string &path, Tab &tab) {
    Tab loaded;
    try {
      loaded.original = read_asset<std::string>(project_path(root_, fs::u8path(path)));
      if(const auto error = sdk::read_tileset_descriptor(Json::parse(loaded.original), loaded.descriptor))
        throw std::runtime_error(error);
      loaded.native_fields=loaded.descriptor.image.empty() || !loaded.descriptor.pages.empty() || !loaded.descriptor.tile_art.empty() || loaded.descriptor.tile_width!=loaded.descriptor.tile_height || loaded.descriptor.spacing || loaded.descriptor.margin;
      if(loaded.native_fields) {loaded.native_source=loaded.original;loaded.loaded=true;tab=std::move(loaded);return;}
      const auto image = relative_path(loaded.descriptor.image);
      loaded.descriptor.image = image.generic_u8string();
      const auto &transparent = loaded.descriptor.transparent;
      if(transparent.find('\0') != transparent.npos) throw std::runtime_error("Invalid image transparency color.");
      loaded.tile_size_draft = loaded.descriptor.tile_size;
      loaded.preview = load_preview(renderer_, project_path(root_, image), loaded.descriptor.tile_size, transparent);
      std::copy(transparent.begin(), transparent.end(), loaded.transparent.begin());
      check_atlas_assignments(loaded.descriptor, tile_count(loaded.preview, loaded.descriptor.tile_size));
      loaded.loaded = true;
      tab = std::move(loaded);
    } catch(const std::exception &error) {
      if(!tab.loaded) tab.descriptor.image = std::move(loaded.descriptor.image);
      tab.error = error.what();
    }
  }

  bool TilesetAssets::uses_file(const std::function<bool(std::string_view)> &matches) const {
    return std::any_of(tabs_.begin(), tabs_.end(), [&](const auto &entry) {
      const auto &[path, tab] = entry;
      if(matches(path) || (!tab.descriptor.image.empty() && matches(tab.descriptor.image))) return true;
      for(const auto &page:tab.descriptor.pages) if(matches(page.image)) return true;
      return false;
    });
  }

  bool TilesetAssets::dirty() const {
    return std::any_of(tabs_.begin(),tabs_.end(),[](const auto &item) {return item.second.dirty || item.second.timing_pending();});
  }

  bool TilesetAssets::active_dirty() const {
    const auto active = tabs_.find(active_tab_);
    return active!=tabs_.end() && (active->second.dirty || active->second.timing_pending());
  }

  bool TilesetAssets::can_history(bool redo) const {
    const auto found=tabs_.find(active_tab_);
    return found!=tabs_.end() && !found->second.timing_pending() && !(redo?found->second.duration_redo:found->second.duration_undo).empty();
  }
  void TilesetAssets::history(bool redo) {
    if(!can_history(redo)) return;auto &tab=tabs_.at(active_tab_);
    auto &from=redo?tab.duration_redo:tab.duration_undo;auto &to=redo?tab.duration_undo:tab.duration_redo;
    auto change=std::move(from.back());from.pop_back();
    auto clip=std::find_if(tab.descriptor.animations.begin(),tab.descriptor.animations.end(),[&](const auto &clip) {return clip.name==change.animation;});
    change.exchange(clip->frames.at(change.frame).duration_ms);tab.selected_tile=int(change.cell);tab.animation_frame=change.frame;
    to.push_back(std::move(change));tab.duration_drafts.clear();tab.dirty=true;tab.error.clear();
  }

  void TilesetAssets::revert(const std::string &path) {
    if(auto tab = tabs_.find(path); tab != tabs_.end()) {
      const int selected = tab->second.selected_tile;
      load(path, tab->second);
      if(!tab->second.dirty) {
        tab->second.selected_tile = std::min(selected, tile_count(tab->second.preview, tab->second.descriptor.tile_size));
        refresh_pending_ = true;
      }
    }
  }

  void TilesetAssets::save(bool all) {
    for(auto &[path, tab] : tabs_)
      if((tab.dirty || tab.timing_pending()) && (all || path==active_tab_)) save(path,tab);
  }

  void TilesetAssets::save(const std::string &path, Tab &tab) {
    const int previous_size = tab.descriptor.tile_size;
    const int previous_width=tab.descriptor.tile_width,previous_height=tab.descriptor.tile_height;
    try {
      if(tab.timing_pending()) throw std::runtime_error("Apply or discard every unapplied frame duration input before saving this tileset.");
      Json json = Json::parse(tab.original);
      if(tab.native_fields) {
        const auto candidate=Json::parse(tab.native_source);sdk::TilesetDescriptor validated;
        if(const auto error=sdk::read_tileset_descriptor(candidate,validated)) throw std::runtime_error(error);
        for(const auto &page:validated.pages) project_path(root_,relative_path(page.image));
        if(!validated.image.empty()) project_path(root_,relative_path(validated.image));
        if(tab.native_source.size()>asset_limit) throw std::runtime_error("Native tileset descriptor exceeds the text limit.");
        write_asset(project_path(root_,fs::u8path(path)),tab.native_source,&tab.original);
        tab.original=tab.native_source;tab.descriptor=std::move(validated);tab.dirty=false;tab.error.clear();refresh_pending_=true;return;
      }
      const std::string_view transparent(tab.transparent.data());
      PreviewImage preview;
      if(json.value("transparent", std::string{}) != transparent)
        preview = load_preview(renderer_, project_path(root_, fs::u8path(tab.descriptor.image)), tab.tile_size_draft, transparent);
      const int count = check_atlas(preview.texture ? preview : tab.preview, tab.tile_size_draft);
      check_atlas_assignments(tab.descriptor, count);
      tab.descriptor.tile_size = tab.tile_size_draft;
      tab.descriptor.tile_width=tab.descriptor.tile_height=tab.tile_size_draft;
      tab.descriptor.transparent = transparent;
      sdk::write_tileset_descriptor(json, tab.descriptor);
      sdk::TilesetDescriptor validated;
      if(const auto error = sdk::read_tileset_descriptor(json, validated)) throw std::runtime_error(error);
      auto text = json.dump(2) + '\n';
      if(text.size() > asset_limit) throw std::runtime_error("Tileset descriptor exceeds the supported size limit.");
      write_asset(project_path(root_, fs::u8path(path)), text, &tab.original);
      tab.original = std::move(text);
      if(preview.texture) tab.preview = std::move(preview);
      tab.selected_tile = std::min(tab.selected_tile, count);
      tab.dirty = false;
      tab.error.clear();
      refresh_pending_ = true;
    } catch(const std::exception &error) {
      tab.descriptor.tile_size = previous_size;
      tab.descriptor.tile_width=previous_width;tab.descriptor.tile_height=previous_height;
      tab.error = error.what();
    }
  }

  void TilesetAssets::draw(const std::string &map_tileset, const MapBrush &map,
                           const std::function<void()> &refresh_files,
                           const std::function<std::vector<std::string>()> &list_pngs) {
    if(map_tileset_ != map_tileset) {
      map_tileset_ = map_tileset;
      map_tab_.clear();
      if(!map_tileset.empty()) {
        try { map_tab_ = descriptor_path(map_tileset); }
        catch(const std::exception &error) { error_ = error.what(); }
        if(!map_tab_.empty()) {
          const auto requested = std::move(pending_tab_);
          open(map_tab_);
          if(!requested.empty()) pending_tab_ = requested;
        }
      }
    }
    if(!error_.empty()) ImGui::TextWrapped("%s", error_.c_str());
    if(ImGui::BeginTabBar("Tileset assets", ImGuiTabBarFlags_FittingPolicyResizeDown)) {
      if(ImGui::TabItemButton("+", ImGuiTabItemFlags_Trailing)) {
        import_source_ = import_descriptor_ = import_image_ = {};
        import_tile_size_ = blit::default_tile_size;
        import_error_.clear();
        project_pngs_ = list_pngs();
        if(project_pngs_.size() == 1) choose_png(project_pngs_.front());
        ImGui::OpenPopup("Import Tileset PNG");
      }
      draw_import();
      const auto requested = std::move(pending_tab_);
      pending_tab_.clear();
      for(auto it = tabs_.begin(); it != tabs_.end();) {
        auto &[path, tab] = *it;
        bool keep = true;
        ImGuiTabItemFlags flags = path == requested ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None;
        if(tab.dirty || tab.timing_pending()) flags |= ImGuiTabItemFlags_UnsavedDocument;
        // Save or discard intentionally before closing a dirty document.
        ImGui::PushID(path.c_str());
        const auto filename = path.c_str() + (path.find_last_of('/') + 1);
        if(ImGui::BeginTabItem(filename,tab.dirty || tab.timing_pending() || path==map_tab_?nullptr:&keep,flags)) {
          ImGui::SetItemTooltip("%s", path.c_str());
          active_tab_ = path;
          if(tab.timing_pending()) {
            ImGui::TextWrapped("Unapplied frame duration input. Apply it in its animation / frame before Save.");
            if(compact_button("Discard unapplied duration inputs")) tab.duration_drafts.clear();
          }
          if(tab.loaded && tab.native_fields) {
            ImGui::TextWrapped("Native tileset / image collection · %zu pages · %zu explicit art records",tab.descriptor.pages.size(),tab.descriptor.tile_art.size());
            ImGui::TextWrapped("Use the 2D viewport's View options -> Native tiles palette to paint all pages / rectangular art. The complete native descriptor below preserves typed metadata, terrain, animation and source information. Empty metadata-only tilesets legitimately have no image.");
            for(const auto &page:tab.descriptor.pages) ImGui::BulletText("%s · %d × %d",page.image.c_str(),page.width,page.height);
            if(ImGui::Button("Validate and save native tileset")) save(path,tab);
            if(!tab.error.empty()) ImGui::TextWrapped("%s",tab.error.c_str());
            if(ImGui::InputTextMultiline("##Native descriptor",&tab.native_source,ImGui::GetContentRegionAvail(),ImGuiInputTextFlags_AllowTabInput)) {tab.dirty=tab.native_source!=tab.original;tab.error.clear();}
          } else if(tab.loaded) {
            if(!tab.error.empty()) ImGui::TextWrapped("%s", tab.error.c_str());
            ImVec2 split_available=ImGui::GetContentRegionAvail();
            const float side_by_side_min_width=ImGui::GetFrameHeight()*24.0f;
            const auto axis=split_available.x>=side_by_side_min_width && split_available.x>=split_available.y*1.15f?SplitAxis::Columns:SplitAxis::Rows;
            auto &ratio=axis==SplitAxis::Columns?tab.horizontal_split:tab.vertical_split;
            const auto spacing=ImGui::GetStyle().ItemSpacing;
            if(axis==SplitAxis::Columns) split_available.x=std::max(0.0f,split_available.x-2.0f*spacing.x);
            else split_available.y=std::max(0.0f,split_available.y-2.0f*spacing.y);
            const float extent=axis==SplitAxis::Columns?split_available.x:split_available.y;
            const float gap=std::max(6.0f,ImGui::GetFrameHeight()*.28f);
            const float minimum=std::min(extent*.4f,ImGui::GetFrameHeight()*6.0f);
            const auto split=split_panel_layout(split_available,axis,gap,ratio,minimum,minimum);
            const ImVec2 atlas_size=axis==SplitAxis::Columns?ImVec2(split.first,split_available.y):ImVec2(split_available.x,split.first);
            if(ImGui::BeginChild("Atlas",atlas_size)) draw_tiles(tab,path==map_tab_,map);
            ImGui::EndChild();
            if(axis==SplitAxis::Columns) ImGui::SameLine();
            split_panel_handle("##tileset_splitter",split,ratio);
            if(axis==SplitAxis::Columns) ImGui::SameLine();
            const ImVec2 properties_size=axis==SplitAxis::Columns?ImVec2(split.second,split_available.y):ImVec2(split_available.x,split.second);
            if(ImGui::BeginChild("Properties",properties_size)) {
              draw_properties(tab);
              draw_terrains(tab,path==map_tab_,map);
            }
            ImGui::EndChild();
          } else {
            if(ImGui::Button("Reload")) load(path, tab);
            if(!tab.error.empty()) ImGui::TextWrapped("%s", tab.error.c_str());
          }
          ImGui::EndTabItem();
        }
        ImGui::PopID();
        if(keep) ++it;
        else {
          if(active_tab_ == path) active_tab_.clear();
          it = tabs_.erase(it);
        }
      }
      ImGui::EndTabBar();
    }
    if(tabs_.empty()) ImGui::TextDisabled("Open a tileset from Project Files or use + to import one.");
    if(refresh_pending_ && refresh_files) {
      refresh_pending_ = false;
      refresh_files();
    }
  }

  // The atlas as laid out in its PNG: click a tile or drag a rectangle to make a stamp.
  // In terrain mode, clicking a tile's corner/edge zone paints the Tag color instead.
  void TilesetAssets::draw_tiles(Tab &tab, bool matches_map, const MapBrush &map) {
    const auto highlight = ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive);
    const bool paints_map = matches_map && map.select_stamp;
    if(paints_map) {
      if(map.brush == 0) ImGui::PushStyleColor(ImGuiCol_Button, highlight);
      const bool erase = ImGui::Button("Eraser");
      if(map.brush == 0) ImGui::PopStyleColor();
      if(erase) map.select_stamp(TileStamp::single(0));
      ImGui::SetItemTooltip("Erase tiles on the map (E while painting).");
    } else ImGui::TextUnformatted("Editing tileset only (not the active map's tileset).");
    const int cell = tab.descriptor.tile_size, columns = cell > 0 ? tab.preview.width / cell : 0;
    const int count = tile_count(tab.preview, cell);
    if(!count || !columns) {
      ImGui::TextDisabled("This PNG has no whole tiles at %d px.", cell);
      return;
    }
    const int rows = (count + columns - 1) / columns;
    if(matches_map && map.brush > 0 && map.brush <= count) tab.selected_tile = map.brush;

    // Fit the atlas width by default, never smaller than a comfortable click target.
    const float available = ImGui::GetContentRegionAvail().x;
    const int readable = std::max(1, int(std::ceil(ImGui::GetFontSize() * 1.5f / cell)));
    const int fitted = std::clamp(int(available / (columns * cell)), readable, 8);
    int zoom = tab.palette_zoom ? tab.palette_zoom : fitted;
    same_line_if_fits("Zoom 8x");
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 6);
    if(ImGui::SliderInt("##zoom", &zoom, 1, 8, "Zoom %dx")) tab.palette_zoom = zoom;
    ImGui::SetItemTooltip("Atlas zoom. Ctrl+wheel over the atlas also zooms.");
    const bool has_terrain = tab.terrain_set >= 0 && tab.terrain_set < int(tab.descriptor.terrains.size());
    if(has_terrain) {
      same_line_if_fits("Tag terrain");
      ImGui::Checkbox("Tag terrain", &tab.tag_terrain);
      ImGui::SetItemTooltip("Click or drag over a tile's corners/edges to paint the Tag color; right click clears.");
    }
    const bool tagging = has_terrain && tab.tag_terrain;
    if(tagging) {
      const auto &terrain=tab.descriptor.terrains[tab.terrain_set];
      if(tab.terrain_color<=0 || static_cast<size_t>(tab.terrain_color)>terrain.colors.size())
        ImGui::TextDisabled("Tag color 0 is No terrain. Add or select a nonzero color before tagging; right-click clears a zone.");
      else ImGui::TextDisabled("Painting tag %d (%s). Click a zone to assign it; right-click clears a zone.",
                               tab.terrain_color,terrain.colors[tab.terrain_color-1].name.c_str());
    } else ImGui::TextDisabled("%s",paints_map?"Click a tile, or drag a rectangle for a multi-tile stamp.":"Click a tile to edit it.");

    if(!ImGui::BeginChild("atlas grid", {0, 0}, ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar)) {
      ImGui::EndChild();
      return;
    }
    const float step = float(cell * zoom);
    const ImVec2 origin = ImGui::GetCursorScreenPos(), size(columns * step, rows * step);
    ImGui::InvisibleButton("atlas", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
    const auto &io = ImGui::GetIO();
    if(io.KeyCtrl) ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY); // Plain wheel still scrolls the atlas.
    const bool hovered = ImGui::IsItemHovered(), active = ImGui::IsItemActive();
    if(hovered && io.KeyCtrl && io.MouseWheel) tab.palette_zoom = std::clamp(zoom + (io.MouseWheel > 0 ? 1 : -1), 1, 8);
    auto &draw = *ImGui::GetWindowDrawList();
    const auto texture = reinterpret_cast<ImTextureID>(tab.preview.texture.get());
    draw.AddRectFilled(origin, {origin.x + size.x, origin.y + size.y}, ImGui::GetColorU32(ImGuiCol_FrameBg));
    draw.AddImage(texture, origin, {origin.x + size.x, origin.y + size.y}, {0, 0},
                  {float(columns * cell) / tab.preview.width, float(rows * cell) / tab.preview.height});
    const auto tile_min = [&](int id) { return ImVec2(origin.x + (id - 1) % columns * step, origin.y + (id - 1) / columns * step); };
    const auto grid = ImGui::GetColorU32(ImGuiCol_Border, .45f);
    for(int x = 1; x < columns; ++x) draw.AddLine({origin.x + x * step, origin.y}, {origin.x + x * step, origin.y + size.y}, grid);
    for(int y = 1; y < rows; ++y) draw.AddLine({origin.x, origin.y + y * step}, {origin.x + size.x, origin.y + y * step}, grid);

    const auto mouse = ImGui::GetMousePos();
    const int hx = std::clamp(int((mouse.x - origin.x) / step), 0, columns - 1);
    const int hy = std::clamp(int((mouse.y - origin.y) / step), 0, rows - 1);
    const int hovered_id = hovered ? hy * columns + hx + 1 : 0;
    const bool hovered_valid = hovered_id > 0 && hovered_id <= count;

    auto *set = has_terrain ? &tab.descriptor.terrains[tab.terrain_set] : nullptr;
    if(tagging && hovered_valid && active) {
      const float fx = (mouse.x - origin.x) / step - hx, fy = (mouse.y - origin.y) / step - hy;
      const bool clear = ImGui::IsMouseDown(ImGuiMouseButton_Right);
      if((clear || ImGui::IsMouseDown(ImGuiMouseButton_Left)) &&
         tag_terrain_at(tab, hovered_id, fx, fy, clear ? 0 : static_cast<uint8_t>(tab.terrain_color)) &&
         matches_map && map.refresh_terrain) map.refresh_terrain(*set);
    }
    if(!tagging) {
      if(active && hovered_valid && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) tab.drag_anchor = std::make_pair(hx, hy);
      if(tab.drag_anchor && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
        const auto [ax, ay] = *tab.drag_anchor;
        const auto stamp = atlas_stamp(columns, count, ax, ay, hx, hy);
        tab.selection[0] = std::min(ax, hx); tab.selection[1] = std::min(ay, hy);
        tab.selection[2] = std::max(ax, hx); tab.selection[3] = std::max(ay, hy);
        tab.selected_tile = std::max<int>(1, stamp.at(0, 0));
        if(paints_map) map.select_stamp(stamp);
        tab.drag_anchor.reset();
      }
      if(!ImGui::IsMouseDown(ImGuiMouseButton_Left) && !ImGui::IsMouseReleased(ImGuiMouseButton_Left)) tab.drag_anchor.reset();
    }

    if(set) {
      // Tagged tiles always show their zones while tagging, so gaps are visible at a glance.
      if(tagging)
        for(const auto &tile : set->tiles) {
          if(!tile.cell || tile.cell > count) continue;
          const auto a = tile_min(tile.cell);
          draw_terrain_tags(draw, *set, tile.colors, a, {a.x + step, a.y + step});
        }
      if(tagging && hovered_valid) {
        const float fx = (mouse.x - origin.x) / step - hx, fy = (mouse.y - origin.y) / step - hy;
        const int slot = terrain_slot_at(set->kind, fx, fy);
        const auto a = tile_min(hovered_id);
        if(slot >= 0) draw_terrain_zone(draw, set->kind, slot, a, {a.x + step, a.y + step}, IM_COL32_WHITE, true);
      }
    }

    const auto outline = [&](ImVec2 a, ImVec2 b, ImU32 color) {
      draw.AddRect(a, b, IM_COL32(0, 0, 0, 220), 0, 0, 4);
      draw.AddRect(a, b, color, 0, 0, 2);
    };
    const auto selection_color = ImGui::GetColorU32(ImGuiCol_CheckMark);
    if(tab.drag_anchor && hovered) {
      const auto [ax, ay] = *tab.drag_anchor;
      outline({origin.x + std::min(ax, hx) * step, origin.y + std::min(ay, hy) * step},
              {origin.x + (std::max(ax, hx) + 1) * step, origin.y + (std::max(ay, hy) + 1) * step}, selection_color);
    } else {
      const int selected = matches_map && map.brush >= 0 ? map.brush : tab.selected_tile;
      const auto *s = tab.selection;
      const bool rectangle = s[2] > s[0] || s[3] > s[1];
      if(rectangle && s[1] * columns + s[0] + 1 == selected)
        outline({origin.x + s[0] * step, origin.y + s[1] * step}, {origin.x + (s[2] + 1) * step, origin.y + (s[3] + 1) * step}, selection_color);
      else if(selected > 0 && selected <= count) {
        const auto a = tile_min(selected);
        outline(a, {a.x + step, a.y + step}, selection_color);
      }
    }
    if(hovered_valid) {
      const auto a = tile_min(hovered_id);
      draw.AddRect(a, {a.x + step, a.y + step}, IM_COL32(255, 255, 255, 160));
      std::string properties;
      for(const auto &[name, assigned] : tab.descriptor.properties)
        if(assigned[hovered_id]) properties += (properties.empty() ? "" : ", ") + name;
      std::string tags;
      if(set)
        for(const auto &tile : set->tiles)
          if(tile.cell == hovered_id) tags = describe_terrain_tags(*set, tile.colors);
      ImGui::SetTooltip("Tile %d (column %d, row %d)%s%s%s%s", hovered_id, hx, hy,
                        properties.empty() ? "" : "\nProperties: ", properties.c_str(),
                        tags.empty() ? "" : "\nTerrain: ", tags.c_str());
    }
    ImGui::EndChild();
  }

  bool TilesetAssets::tag_terrain_at(Tab &tab, int tile, float fx, float fy, uint8_t color) {
    if(tab.terrain_set < 0 || tab.terrain_set >= int(tab.descriptor.terrains.size()) || tile <= 0 || tile>tile_count(tab.preview,tab.descriptor.tile_size)) return false;
    auto &set = tab.descriptor.terrains[tab.terrain_set];
    const int slot = terrain_slot_at(set.kind, std::clamp(fx, 0.f, .999f), std::clamp(fy, 0.f, .999f));
    if(slot < 0 || !sdk::terrain_slot_active(set.kind, unsigned(slot))) return false;
    auto entry = std::find_if(set.tiles.begin(), set.tiles.end(), [&](const auto &t) { return t.cell == tile; });
    if(entry == set.tiles.end()) {
      if(!color) return false;
      set.tiles.push_back({static_cast<blit::TileRef>(tile), {}});
      entry = set.tiles.end() - 1;
    }
    if(entry->colors[slot] == color) return false;
    entry->colors[slot] = color;
    if(std::all_of(entry->colors.begin(), entry->colors.end(), [](uint8_t id) { return id == 0; })) set.tiles.erase(entry);
    tab.dirty = true;
    tab.error.clear();
    return true;
  }

  bool TilesetAssets::detect_terrain(Tab &tab) {
    if(tab.terrain_set < 0 || tab.terrain_set >= int(tab.descriptor.terrains.size())) return false;
    auto &set = tab.descriptor.terrains[tab.terrain_set];
    const int size = tab.descriptor.tile_size, columns = size > 0 ? tab.preview.width / size : 0;
    const int count = tile_count(tab.preview, size);
    std::vector<blit::TileRef> cells;
    for(int y = tab.selection[1]; y <= tab.selection[3]; ++y)
      for(int x = tab.selection[0]; x <= tab.selection[2]; ++x)
        if(const int id = y * columns + x + 1; id >= 1 && id <= count) cells.push_back(static_cast<blit::TileRef>(id));
    // Decode the saved PNG exactly as the palette does, including the color key.
    PngPixels png;
    try {
      if(auto error = png.decode(read_png(project_path(root_, relative_path(tab.descriptor.image)))); !error.empty()) {
        tab.detect_status = error;
        return false;
      }
    } catch(const std::exception &error) {
      tab.detect_status = error.what();
      return false;
    }
    if(const auto &key = tab.descriptor.transparent; !key.empty()) {
      unsigned rgb = 0;
      std::sscanf(key.c_str(), "%x", &rgb);
      for(auto *p = png.pixels.get(), *end = p + size_t(4) * png.width * png.height; p != end; p += 4)
        if(((unsigned(p[0]) << 16) | (unsigned(p[1]) << 8) | p[2]) == rgb) p[3] = 0;
    }
    const auto found = detect_terrain_tags(png.pixels.get(), png.width, png.height, size, set, cells);
    if(!found.error.empty()) {
      tab.detect_status = found.error;
      return false;
    }
    tab.detect_undo = set.tiles;
    tab.detect_undo_set = tab.terrain_set;
    set.tiles.erase(std::remove_if(set.tiles.begin(), set.tiles.end(), [&](const auto &tile) {
      return std::find(cells.begin(), cells.end(), tile.cell) != cells.end();
    }), set.tiles.end());
    set.tiles.insert(set.tiles.end(), found.tiles.begin(), found.tiles.end());
    tab.detect_status = "Tagged " + std::to_string(found.tiles.size()) + " of " + std::to_string(cells.size()) +
                        " selected tiles. Check them on the atlas with Tag terrain on.";
    tab.dirty = true;
    tab.error.clear();
    return true;
  }

  void TilesetAssets::draw_properties(Tab &tab) {
    ImGui::Text("Tile %d properties", tab.selected_tile);
    ImGui::SameLine();
    if(compact_button("Settings")) ImGui::OpenPopup("Tileset Settings");
    ImGui::SetItemTooltip("Tileset Settings");
    if(ImGui::BeginPopup("Tileset Settings")) {
      ImGui::SetNextItemWidth(ImGui::GetFontSize() * 6);
      if(ImGui::InputInt("Tile size (px)", &tab.tile_size_draft, 0)) {
        tab.dirty = true;
        tab.error.clear();
      }
      ImGui::SetItemTooltip("Square cell edge length. The atlas and associated maps update after saving.");
      ImGui::SetNextItemWidth(ImGui::GetFontSize() * 6);
      if(ImGui::InputText("Transparent RGB (optional)", tab.transparent.data(), tab.transparent.size(), ImGuiInputTextFlags_CharsHexadecimal)) {
        tab.dirty = true;
        tab.error.clear();
      }
      ImGui::SeparatorText("Tileset Properties");
      for(auto &[name, assignments] : tab.descriptor.properties) {
        ImGui::PushID(&assignments);
        const bool remove = compact_button("Delete");
        ImGui::SameLine();
        ImGui::TextUnformatted(name.c_str());
        ImGui::PopID();
        if(remove) tab.delete_property = name;
      }
      const bool enter = ImGui::InputTextWithHint("##property name", "New property name", tab.property_name.data(),
                                                 tab.property_name.size(), ImGuiInputTextFlags_EnterReturnsTrue);
      ImGui::SameLine();
      const bool add = ImGui::Button("Add Property");
      if((enter || add) && tab.property_name[0] && tab.descriptor.properties.try_emplace(tab.property_name.data()).second) {
        tab.property_name = {};
        tab.dirty = true;
      }
      ImGui::EndPopup();
    }
    if(!tab.delete_property.empty() && !ImGui::IsPopupOpen("Delete Tileset Property")) {
      ImGui::OpenPopup("Delete Tileset Property");
    }
    if(tab.descriptor.properties.empty()) ImGui::TextDisabled("Define properties in Settings.");
    for(auto &[name, assignments] : tab.descriptor.properties) {
      ImGui::PushID(&assignments);
      bool assigned = assignments.test(tab.selected_tile);
      if(ImGui::Checkbox("##assigned", &assigned)) {
        assignments.set(tab.selected_tile, assigned);
        tab.dirty = true;
      }
      ImGui::SameLine();
      ImGui::TextUnformatted(name.c_str());
      ImGui::PopID();
    }
    if(ImGui::BeginPopupModal("Delete Tileset Property", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
      const auto property = tab.descriptor.properties.find(tab.delete_property);
      if(property != tab.descriptor.properties.end()) {
        const auto count = property->second.count();
        ImGui::TextWrapped("Delete '%s' from this tileset? This removes it from %zu tile%s.", property->first.c_str(),
                           count, count == 1 ? "" : "s");
        if(ImGui::Button("Delete Property")) {
          tab.descriptor.properties.erase(property);
          tab.dirty = true;
          tab.delete_property.clear();
          ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if(ImGui::Button("Cancel")) {
          tab.delete_property.clear();
          ImGui::CloseCurrentPopup();
        }
      } else ImGui::CloseCurrentPopup();
      ImGui::EndPopup();
    }
    draw_animation(tab);
    ImGui::Separator();
    ImGui::TextWrapped("Image: %s", tab.descriptor.image.c_str());
  }

  void TilesetAssets::draw_terrains(Tab &tab, bool matches_map, const MapBrush &map) {
    if(!disclosure_separator_row("##terrain_wang_sets","Terrain / Wang Sets",
       ImGuiTreeNodeFlags_DefaultOpen|ImGuiTreeNodeFlags_SpanAvailWidth|ImGuiTreeNodeFlags_FramePadding|ImGuiTreeNodeFlags_NoTreePushOnOpen)) return;
    auto &sets = tab.descriptor.terrains;
    bool edited = false;
    const auto changed = [&] { tab.dirty = true; tab.error.clear(); edited = true; };
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::InputTextWithHint("##terrain set name", "New / renamed set name", tab.terrain_name.data(), tab.terrain_name.size());
    const std::string_view draft = tab.terrain_name.data();
    const bool valid_name = draft.find_first_not_of(" \t\r\n") != draft.npos &&
      std::none_of(sets.begin(), sets.end(), [&](const auto &set) { return set.name == draft; });
    ImGui::BeginDisabled(!valid_name);
    if(ImGui::Button("Create Set")) {
      sdk::TerrainSet set;
      set.name.assign(draft);
      sets.push_back(std::move(set));
      tab.terrain_set = int(sets.size()) - 1;
      tab.terrain_color = 0;
      tab.terrain_name = {};
      tab.tag_terrain = true;
      changed();
    }
    ImGui::EndDisabled();
    if(sets.empty()) {
      ImGui::TextWrapped("Create a Corner, Edge, or Mixed set, then tag atlas tiles to describe their transitions.");
      return;
    }
    tab.terrain_set = std::clamp(tab.terrain_set, 0, int(sets.size()) - 1);
    ImGui::SetNextItemWidth(-FLT_MIN);
    if(ImGui::BeginCombo("##terrain set", sets[tab.terrain_set].name.c_str())) {
      for(size_t i = 0; i < sets.size(); ++i) {
        ImGui::PushID(int(i));
        if(ImGui::Selectable(sets[i].name.c_str(), int(i) == tab.terrain_set)) {
          tab.terrain_set = int(i);
          tab.terrain_color = 0;
        }
        ImGui::PopID();
      }
      ImGui::EndCombo();
    }
    auto &set = sets[tab.terrain_set];
    ImGui::BeginDisabled(!valid_name);
    if(ImGui::Button("Rename Set")) { set.name.assign(draft); tab.terrain_name = {}; changed(); }
    ImGui::EndDisabled();
    same_line_if_fits("Delete Set");
    if(ImGui::Button("Delete Set")) ImGui::OpenPopup("Delete Terrain Set");
    if(ImGui::BeginPopupModal("Delete Terrain Set", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
      ImGui::TextWrapped("Delete '%s' and all its tile tags? Map tile art is not changed.", set.name.c_str());
      if(ImGui::Button("Delete")) {
        sets.erase(sets.begin() + tab.terrain_set);
        tab.detect_undo.reset();
        tab.terrain_set = -1;
        tab.terrain_color = 0;
        changed();
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
      }
      ImGui::SameLine();
      if(ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
      ImGui::EndPopup();
    }
    int kind = int(set.kind);
    ImGui::TextUnformatted("Tags");
    ImGui::SetNextItemWidth(-FLT_MIN);
    if(ImGui::Combo("##terrain kind", &kind, "Corner\0Edge\0Mixed (edges + corners)\0")) {
      set.kind = static_cast<sdk::TerrainKind>(kind);
      tab.detect_undo.reset();
      for(auto &tile : set.tiles)
        for(size_t slot = 0; slot < tile.colors.size(); ++slot)
          if(!sdk::terrain_slot_active(set.kind, slot)) tile.colors[slot] = 0;
      changed();
    }
    ImGui::SetItemTooltip("Corner: shared vertices. Edge: shared edges (roads). Mixed: both. Changing kind clears inactive tags.");
    tab.terrain_color = std::clamp(tab.terrain_color, 0, int(set.colors.size()));
    const auto color_name = [&](int id) { return id ? set.colors[id - 1].name.c_str() : "0: No terrain"; };
    ImGui::TextUnformatted("Tag color");
    ImGui::SetNextItemWidth(-FLT_MIN);
    if(ImGui::BeginCombo("##terrain tag color", color_name(tab.terrain_color))) {
      for(size_t id = 0; id <= set.colors.size(); ++id) {
        ImGui::PushID(int(id));
        if(ImGui::Selectable(color_name(int(id)), tab.terrain_color == int(id))) tab.terrain_color = int(id);
        ImGui::PopID();
      }
      ImGui::EndCombo();
    }
    ImGui::SetItemTooltip("Selects the tag ID used by atlas clicks; it changes the active brush immediately. ID 0 means no terrain. Save the tileset to persist painted tags.");
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::InputTextWithHint("##terrain color name", "New terrain name (Dirt, Grass, Road...)",
      tab.terrain_color_name.data(), tab.terrain_color_name.size());
    const std::string_view color_draft = tab.terrain_color_name.data();
    const bool valid_color = color_draft.find_first_not_of(" \t\r\n") != color_draft.npos && set.colors.size() < 255 &&
      std::none_of(set.colors.begin(), set.colors.end(), [&](const auto &color) { return color.name == color_draft; });
    ImGui::BeginDisabled(!valid_color);
    if(ImGui::Button("Add Terrain Color")) {
      set.colors.push_back({std::string(color_draft), "#77aa55", static_cast<blit::TileRef>(tab.selected_tile)});
      tab.terrain_color = int(set.colors.size());
      tab.terrain_color_name = {};
      changed();
    }
    ImGui::EndDisabled();
    if(tab.terrain_color) {
      auto &color = set.colors[tab.terrain_color - 1];
      ImGui::TextUnformatted("Terrain name");
      ImGui::SetNextItemWidth(-FLT_MIN);
      if(ImGui::InputText("##terrain color label", &color.name)) changed();
      unsigned rgb = 0;
      std::sscanf(color.color.c_str(), "#%x", &rgb);
      float tint[] = {float((rgb >> 16) & 255) / 255, float((rgb >> 8) & 255) / 255, float(rgb & 255) / 255};
      if(ImGui::ColorEdit3("Terrain color", tint, ImGuiColorEditFlags_NoInputs)) {
        char hex[8];
        std::snprintf(hex, sizeof(hex), "#%02x%02x%02x", int(tint[0] * 255 + .5f), int(tint[1] * 255 + .5f), int(tint[2] * 255 + .5f));
        color.color = hex;
        changed();
      }
      int representative = color.cell;
      ImGui::TextUnformatted("Representative tile");
      ImGui::SetNextItemWidth(-FLT_MIN);
      if(ImGui::InputInt("##terrain representative", &representative, 0, 0)) {
        color.cell = static_cast<blit::TileRef>(std::clamp(representative, 0, tile_count(tab.preview, tab.descriptor.tile_size)));
        changed();
      }
      ImGui::SetItemTooltip("One-based atlas tile ID; 0 means no representative image. This does not assign transition tags.");
      if(ImGui::Button("Use Selected Tile")) { color.cell = static_cast<blit::TileRef>(tab.selected_tile); changed(); }
      ImGui::SetItemTooltip("Make tile %d this terrain's representative image.", tab.selected_tile);
      same_line_if_fits("Remove Color");
      if(ImGui::Button("Remove Color")) {
        const auto removed = static_cast<uint8_t>(tab.terrain_color);
        set.colors.erase(set.colors.begin() + tab.terrain_color - 1);
        tab.detect_undo.reset();
        for(auto &tile : set.tiles) for(auto &id : tile.colors)
          if(id == removed) id = 0; else if(id > removed) --id;
        tab.terrain_color = 0;
        changed();
      }
    }
    if(matches_map && map.select_terrain) {
      if(ImGui::Button("Paint Map With This Terrain")) map.select_terrain(set, static_cast<uint8_t>(tab.terrain_color));
      ImGui::SetItemTooltip("Use this set and Tag color as the map brush. Tag edits apply to the brush immediately; save the tileset to keep them.");
    }

    ImGui::SeparatorText("Coverage");
    if(set.colors.empty()) {
      ImGui::TextWrapped("Add a terrain color to start tagging.");
    } else {
      if(set.kind == sdk::TerrainKind::Mixed)
        ImGui::TextWrapped("Mixed sets need a tile for every corner and edge combination painting can produce. "
                           "A 47-tile \"blob\" layout covers only some, so painting stops where one is missing.");
      // One color only ever meets unpainted cells, so its transitions always count them.
      const bool single = set.colors.size() == 1;
      bool include_empty = tab.coverage_empty || single;
      ImGui::BeginDisabled(single);
      if(ImGui::Checkbox("Count edges against unpainted cells", &include_empty)) tab.coverage_empty = include_empty;
      ImGui::EndDisabled();
      ImGui::SetItemTooltip("Also require transitions to empty cells, e.g. water painted onto a blank map.");
      const auto coverage = terrain_coverage(set, include_empty, 48);
      if(!coverage.counted)
        ImGui::TextWrapped("Too many combinations to list (more than %u); %zu tiles tagged.", terrain_coverage_limit, set.tiles.size());
      else if(coverage.covered == coverage.required) ImGui::TextUnformatted("Every combination has a tile.");
      else {
        ImGui::TextWrapped("%zu of %zu combinations have a tile. Missing ones fail when painting; click one to tag tile %d with it.",
                           coverage.covered, coverage.required, tab.selected_tile);
        const float swatch = ImGui::GetFontSize() * 1.6f;
        const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
        auto &draw = *ImGui::GetWindowDrawList();
        for(size_t i = 0; i < coverage.missing.size(); ++i) {
          if(i && ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + swatch <= right) ImGui::SameLine();
          ImGui::PushID(int(i));
          const auto &signature = coverage.missing[i];
          if(ImGui::InvisibleButton("missing", {swatch, swatch})) {
            auto tagged = std::find_if(set.tiles.begin(), set.tiles.end(), [&](const auto &tile) { return tile.cell == tab.selected_tile; });
            if(tagged == set.tiles.end()) set.tiles.push_back({static_cast<blit::TileRef>(tab.selected_tile), signature});
            else tagged->colors = signature;
            changed();
          }
          const auto a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
          for(int slot = 0; slot < 8; ++slot)
            if(sdk::terrain_slot_active(set.kind, unsigned(slot)))
              draw_terrain_zone(draw, set.kind, slot, a, b, terrain_color(set, signature[slot], 255));
          draw.AddRect(a, b, ImGui::GetColorU32(ImGui::IsItemHovered() ? ImGuiCol_Text : ImGuiCol_Border));
          ImGui::SetItemTooltip("%s", describe_terrain_tags(set, signature).c_str());
          ImGui::PopID();
        }
        if(coverage.missing.size() < coverage.required - coverage.covered)
          ImGui::TextDisabled("...and %zu more.", coverage.required - coverage.covered - coverage.missing.size());
      }
    }

    ImGui::SeparatorText("Detect from art");
    const int *s = tab.selection;
    const int selected_tiles = (s[2] - s[0] + 1) * (s[3] - s[1] + 1);
    ImGui::TextWrapped("Tags the selected tiles by comparing each corner/edge with every terrain's representative tile. "
                       "With Tag terrain off, drag across the atlas to select a block. Selected: %d tile%s.",
                       selected_tiles, selected_tiles == 1 ? "" : "s");
    if(ImGui::Button("Detect Tags From Art") && detect_terrain(tab)) edited = true;
    ImGui::SetItemTooltip("Replaces the selected tiles' tags in this set. Check the result on the atlas.");
    same_line_if_fits("Undo Detection");
    ImGui::BeginDisabled(!tab.detect_undo || tab.detect_undo_set != tab.terrain_set);
    if(ImGui::Button("Undo Detection")) {
      set.tiles = std::move(*tab.detect_undo);
      tab.detect_undo.reset();
      tab.detect_status = "Restored the tags from before the detection.";
      changed();
    }
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("Restore this set's tags as they were before the last detection, discarding later tag edits.");
    if(!tab.detect_status.empty()) ImGui::TextWrapped("%s", tab.detect_status.c_str());

    ImGui::SeparatorText("Selected tile");
    const auto cell = static_cast<blit::TileRef>(tab.selected_tile);
    auto tagged = std::find_if(set.tiles.begin(), set.tiles.end(), [&](const auto &tile) { return tile.cell == cell; });
    std::array<uint8_t, 8> signature{};
    if(tagged != set.tiles.end()) signature = tagged->colors;
    const auto assign = [&](const std::array<uint8_t, 8> &colors) {
      if(tagged == set.tiles.end()) { set.tiles.push_back({cell, colors}); tagged = set.tiles.end() - 1; }
      else tagged->colors = colors;
      changed();
    };
    ImGui::Text("Tile %d: %s", tab.selected_tile, tagged == set.tiles.end() ? "unassigned" : "terrain tagged");
    if(ImGui::Button("Fill Active Tags")) {
      for(size_t slot = 0; slot < signature.size(); ++slot)
        if(sdk::terrain_slot_active(set.kind, slot)) signature[slot] = static_cast<uint8_t>(tab.terrain_color);
      assign(signature);
    }
    same_line_if_fits("Unassign Tile");
    ImGui::BeginDisabled(tagged == set.tiles.end());
    if(ImGui::Button("Unassign Tile") && tagged != set.tiles.end()) {
      set.tiles.erase(tagged);
      tagged = set.tiles.end();
      signature = {};
      changed();
    }
    ImGui::EndDisabled();
    const float radius = ImGui::GetFontSize() * .65f;
    const float size = std::max(ImGui::GetFontSize() * 4, std::min(ImGui::GetContentRegionAvail().x - 4 * radius, ImGui::GetFontSize() * 8));
    const auto origin = ImGui::GetCursorScreenPos();
    const ImVec2 art(origin.x + 2 * radius, origin.y + 2 * radius);
    const int tile_size = tab.descriptor.tile_size, columns = tab.preview.width / tile_size;
    const int x = (tab.selected_tile - 1) % columns * tile_size, y = (tab.selected_tile - 1) / columns * tile_size;
    auto *draw = ImGui::GetWindowDrawList();
    draw->AddImage(reinterpret_cast<ImTextureID>(tab.preview.texture.get()), art, {art.x + size, art.y + size},
      {float(x) / tab.preview.width, float(y) / tab.preview.height},
      {float(x + tile_size) / tab.preview.width, float(y + tile_size) / tab.preview.height});
    static constexpr float positions[8][2] = {{.5f, 0}, {1, 0}, {1, .5f}, {1, 1}, {.5f, 1}, {0, 1}, {0, .5f}, {0, 0}};
    static constexpr const char *labels[8] = {"Top edge", "Top-right corner", "Right edge", "Bottom-right corner", "Bottom edge", "Bottom-left corner", "Left edge", "Top-left corner"};
    for(size_t slot = 0; slot < signature.size(); ++slot) {
      if(!sdk::terrain_slot_active(set.kind, slot)) continue;
      ImGui::PushID(int(slot));
      const ImVec2 point(art.x + positions[slot][0] * size, art.y + positions[slot][1] * size);
      ImGui::SetCursorScreenPos({point.x - radius, point.y - radius});
      ImGui::InvisibleButton("terrain tag", {2 * radius, 2 * radius}, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
      if(ImGui::IsItemClicked(ImGuiMouseButton_Left) || ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
        signature[slot] = ImGui::IsItemClicked(ImGuiMouseButton_Right) ? 0 : static_cast<uint8_t>(tab.terrain_color);
        assign(signature);
      }
      ImGui::SetItemTooltip("%s: %s\nClick assigns Tag color; right click clears.", labels[slot], color_name(signature[slot]));
      unsigned rgb = 0x555555;
      if(signature[slot]) std::sscanf(set.colors[signature[slot] - 1].color.c_str(), "#%x", &rgb);
      draw->AddCircleFilled(point, radius, IM_COL32((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255, 255));
      draw->AddCircle(point, radius, IM_COL32(255, 255, 255, 255), 0, 2);
      char id[4];
      std::snprintf(id, sizeof(id), "%u", unsigned(signature[slot]));
      const auto text_size = ImGui::CalcTextSize(id);
      const ImVec2 text(point.x - text_size.x * .5f, point.y - text_size.y * .5f);
      draw->AddText({text.x + 1, text.y + 1}, IM_COL32(0, 0, 0, 255), id);
      draw->AddText(text, IM_COL32(255, 255, 255, 255), id);
      ImGui::PopID();
    }
    ImGui::SetCursorScreenPos({origin.x, origin.y + size + 4 * radius});
    ImGui::Dummy({size + 4 * radius, 1});
    ImGui::TextWrapped("Click edge/corner circles to assign Tag color; right click clears. Or turn on Tag terrain and paint tags straight onto the atlas. Empty map tile 0 is always untagged.");
    if(edited && matches_map && map.refresh_terrain) map.refresh_terrain(set);
  }

  void TilesetAssets::draw_animation(Tab &tab) {
    if(!disclosure_separator_row("##tile_animation","Tile Animation",
       ImGuiTreeNodeFlags_DefaultOpen|ImGuiTreeNodeFlags_SpanAvailWidth|ImGuiTreeNodeFlags_FramePadding|ImGuiTreeNodeFlags_NoTreePushOnOpen)) return;
    auto &animations = tab.descriptor.animations;
    const auto base = static_cast<blit::TileRef>(tab.selected_tile);
    auto clip = std::find_if(animations.begin(), animations.end(), [base](const auto &entry) { return entry.cell == base; });
    const bool existing = clip != animations.end();
    if(existing) ImGui::TextUnformatted(clip->name.c_str());
    const bool enter = ImGui::InputTextWithHint("##animation name", "Animation name", tab.animation_name.data(),
      tab.animation_name.size(), ImGuiInputTextFlags_EnterReturnsTrue);
    const std::string_view name = tab.animation_name.data();
    const bool valid_name = name.find_first_not_of(" \t\r\n") != name.npos &&
      std::none_of(animations.begin(), animations.end(), [&](const auto &entry) { return entry.name == name; });
    const auto changed=[&](bool structure=true) {tab.dirty=true;tab.error.clear();if(structure) {tab.duration_undo.clear();tab.duration_redo.clear();}};
    ImGui::BeginDisabled(!valid_name);
    const bool apply = ImGui::Button(existing ? "Rename Animation" : "Add Animation");
    ImGui::EndDisabled();
    if(valid_name && (enter || apply)) {
      if(existing) clip->name.assign(name);
      else {
        animations.push_back({std::string(name), base, {{base, 100}}});
        clip = animations.end() - 1;
        tab.animation_frame = 0;
      }
      tab.animation_name = {};
      changed();
    }
    if(clip == animations.end()) return;
    if(ImGui::Button("Remove Animation")) {
      animations.erase(clip);
      tab.animation_name = {};
      changed();
      return;
    }

    const int size = tab.descriptor.tile_size;
    const int count = tile_count(tab.preview, size), columns = tab.preview.width / size;
    const int tile = sdk::tile_animation_cell(*clip, uint64_t(ImGui::GetTime() * 1000)) - 1;
    const int x = tile % columns * size, y = tile / columns * size;
    const ImVec2 uv0(float(x) / tab.preview.width, float(y) / tab.preview.height);
    const ImVec2 uv1(float(x + size) / tab.preview.width, float(y + size) / tab.preview.height);
    const float preview = ImGui::GetFontSize() * 3;
    ImGui::Image(reinterpret_cast<ImTextureID>(tab.preview.texture.get()), {preview, preview}, uv0, uv1);

    auto &frames = clip->frames;
    auto &selection = tab.animation_frame;
    selection = std::min(selection, frames.size() - 1);
    draw_frame_timing_list("##animation frames", "Tile", frames, selection,
                           {-FLT_MIN, ImGui::GetTextLineHeightWithSpacing() * 5});

    ImGui::PushID(static_cast<int>(selection));
    auto &frame = frames[selection];
    int cell = frame.cell;
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 7);
    if(ImGui::InputInt("Frame tile ID", &cell)) {
      frame.cell = static_cast<blit::TileRef>(std::clamp(cell, 1, count));
      changed();
    }
    unsigned duration = frame.duration_ms;
    auto &duration_draft=tab.duration_drafts[{clip->name,selection,frame.cell}];
    if(input_frame_duration(duration_draft,duration,sdk::TileAnimation::max_duration_ms)) {
      if(tab.duration_undo.size()==20) tab.duration_undo.erase(tab.duration_undo.begin());
      tab.duration_undo.push_back({clip->name,selection,frame.cell,frame.duration_ms});tab.duration_redo.clear();
      frame.duration_ms=duration;changed(false);
    }
    ImGui::PopID();

    ImGui::BeginDisabled(!selection);
    if(compact_button("Up")) { std::swap(frames[selection], frames[selection - 1]); --selection; changed(); }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(selection + 1 == frames.size());
    if(compact_button("Down")) { std::swap(frames[selection], frames[selection + 1]); ++selection; changed(); }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(frames.size() == 1);
    if(compact_button("Remove Frame")) {
      frames.erase(frames.begin() + selection);
      selection = std::min(selection, frames.size() - 1);
      changed();
    }
    ImGui::EndDisabled();
    ImGui::BeginDisabled(frames.size() == sdk::TileAnimation::max_frames);
    if(ImGui::Button("Add Frame")) {
      frames.push_back(frames[selection]);
      selection = frames.size() - 1;
      changed();
    }
    ImGui::EndDisabled();
  }

  void TilesetAssets::choose_png(std::string path) {
    const auto source = fs::u8path(path);
    auto descriptor = fs::path("assets/tileset") / source.filename();
    descriptor.replace_extension(descriptor_suffix);
    import_source_ = std::move(path);
    import_descriptor_ = descriptor.generic_u8string();
    import_image_.clear();
    import_error_.clear();
  }

  void TilesetAssets::draw_import() {
    if(!ImGui::BeginPopupModal("Import Tileset PNG", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    if(ImGui::BeginCombo("Project PNG", import_source_.empty() ? "Choose an image" : import_source_.c_str())) {
      if(project_pngs_.empty()) ImGui::TextDisabled("No PNGs in this project.");
      for(const auto &path : project_pngs_)
        if(ImGui::Selectable(path.c_str(), path == import_source_)) choose_png(path);
      ImGui::EndCombo();
    }
#ifdef _WIN32
    if(ImGui::Button("Browse for PNG...")) {
      try {
        if(auto source = browse_png(root_); !source.empty()) choose_png(std::move(source));
      } catch(const std::exception &error) { import_error_ = error.what(); }
    }
#elif !defined(__EMSCRIPTEN__)
    if(ImGui::InputText("External PNG path (optional)", &import_source_)) {
      auto descriptor = fs::path("assets/tileset") / fs::u8path(import_source_).filename();
      if(!descriptor.empty()) descriptor.replace_extension(descriptor_suffix);
      import_descriptor_ = descriptor.generic_u8string();
    }
#endif
    ImGui::InputText("Tileset file", &import_descriptor_);
    ImGui::InputInt("Tile size (px)", &import_tile_size_, 0);
    if(fs::u8path(import_source_).is_absolute())
      ImGui::InputTextWithHint("Project PNG copy path", "Defaults to beside the tileset", &import_image_);
    ImGui::BeginDisabled(import_source_.empty() || import_descriptor_.empty());
    if(ImGui::Button("Import")) {
      try {
        import_png();
        ImGui::CloseCurrentPopup();
      } catch(const std::exception &error) { import_error_ = error.what(); }
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if(ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
    if(!import_error_.empty()) ImGui::TextWrapped("%s", import_error_.c_str());
    ImGui::EndPopup();
  }

  void TilesetAssets::import_png() {
    if(root_.empty()) throw std::runtime_error("Open a project before importing a tileset.");
    const auto name = descriptor_path(import_descriptor_);
    if(const auto tab = tabs_.find(name); tab != tabs_.end() && tab->second.dirty)
      throw std::runtime_error("This descriptor has unsaved edits in an open tab.");
    const auto descriptor = fs::u8path(name);
    if(descriptor.parent_path() == "assets/tileset") ensure_asset_folder(root_, descriptor.parent_path());
    const auto output = project_path(root_, descriptor);
    if(fs::symlink_status(output).type() != fs::file_type::not_found)
      throw std::runtime_error("Tileset descriptor already exists.");
    if(!fs::is_directory(output.parent_path())) throw std::runtime_error("The descriptor folder must already exist.");
    const auto source = fs::u8path(import_source_);
    const bool copy = source.is_absolute();
    if(!copy && !import_image_.empty()) throw std::runtime_error("A PNG copy path is only used with an absolute source path.");
    const auto image = copy ? (!import_image_.empty() ? relative_path(import_image_) : descriptor.parent_path() / source.filename())
                            : relative_path(import_source_);
    const auto image_path = project_path(root_, image);
    if(!is_png(image)) throw std::runtime_error("The tileset image path must end with .png.");
    auto bytes = read_png(copy ? source : image_path);
    auto preview = decode_preview(renderer_, bytes, import_tile_size_);
    sdk::TilesetDescriptor asset;
    asset.image = image.generic_u8string();
    asset.tile_size = import_tile_size_;
    asset.tile_width=asset.tile_height=import_tile_size_;
    auto json = Json::object();
    sdk::write_tileset_descriptor(json, asset);
    auto text = json.dump(2) + '\n';
    if(copy) {
      if(fs::symlink_status(image_path).type() != fs::file_type::not_found) throw std::runtime_error("PNG copy destination already exists.");
      if(!fs::is_directory(image_path.parent_path())) throw std::runtime_error("The PNG copy folder must already exist.");
      write_asset(image_path, {reinterpret_cast<const char *>(bytes.data()), bytes.size()});
    }
    try { write_asset(output, text); }
    catch(...) {
      if(copy) { std::error_code error; fs::remove(image_path, error); }
      throw;
    }
    auto &tab = tabs_[name];
    tab = {};
    tab.descriptor = std::move(asset);
    tab.tile_size_draft = tab.descriptor.tile_size;
    tab.original = std::move(text);
    tab.preview = std::move(preview);
    tab.loaded = true;
    pending_tab_ = name;
    refresh_pending_ = true;
  }
}
