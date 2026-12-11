#include "scene_preview.hpp"
#include "asset_path_ui.hpp"
#include "builtin_defaults.hpp"
#include "entity_reference.hpp"
#include "documents.hpp"
#include "project.hpp"
#include "project_file_publication.hpp"
#include "project_paths.hpp"
#ifndef __EMSCRIPTEN__
#include "three_d_preview.hpp"
#include "three_d_transform.hpp"
#endif
#include "scene_metadata.hpp"
#include "map_edit.hpp"
#include "toolbar.hpp"
#include "../libs/world/native_map_association.hpp"
#include "numeric_field.hpp"
#include <set>

#include <imgui.h>
#include <imgui_internal.h> // Custom combo previews render literal names.
#include <misc/cpp/imgui_stdlib.h>
#include <algorithm>
#include <deque>
#include <fstream>
#include <stdexcept>
#include <cmath>
#include <cstdio>

namespace editor {
  namespace fs = std::filesystem;

  std::optional<uint32_t> pick_field_choice(const sdk::FieldInfo &field, const char *value, const char *label) {
    uint32_t current = 0;
    const bool known = sdk::parse_value(sdk::FieldType::UInt32, value, &current);
    const auto *choice = known ? scene_field_choice(field, current) : nullptr;
    std::optional<uint32_t> selected;
    if(ImGui::BeginCombo(label, nullptr, ImGuiComboFlags_CustomPreview)) {
      for(uint8_t i = 0; i < field.choice_count; ++i) {
        const auto &entry = field.choices[i];
        ImGui::PushID(i);
        const bool active = known && current == entry.value;
        if(literal_selectable("##value", entry.name, active)) selected = entry.value;
        if(active) ImGui::SetItemDefaultFocus();
        ImGui::PopID();
      }
      ImGui::EndCombo();
    }
    if(ImGui::BeginComboPreview()) {
      ImGui::TextUnformatted(choice ? choice->name : known ? value : "Choose value");
      ImGui::EndComboPreview();
    }
    return selected;
  }

  struct MapDocument {
    explicit MapDocument(fs::path path):path(std::move(path)),display_path(this->path.generic_u8string()) {}

    // For an appended layer, layer is the previous paint target and added_layer is its name.
    // Order and solidity edits each carry the previous value instead of tile art.
    struct CellEdit {
      uint64_t cell;
      blit::TileRef tile = 0;
      uint8_t transform = 0;
      sdk::SolidOverride solidity = sdk::SolidOverride::Inherit;
      bool stored=true;
    };
    struct TileEdit {
      size_t layer;uint64_t cell;
      blit::TileRef tile;uint8_t transform;
      uint64_t revision = 0;
      std::string added_layer{};
      std::optional<int32_t> order{};
      std::optional<sdk::SolidOverride> solidity{};
      uint64_t file_revision = 0;
      std::vector<CellEdit> cells{}; // One original snapshot per changed cell in a stroke.
      std::optional<LayerProperties> properties{};
    };

    struct FileRevision {
      uint64_t current = 0, saved = 0;
      bool dirty() const { return current != saved; }
    } native, sidecar;

    FileRevision &edit_file(const TileEdit &edit) { return edit.solidity ? sidecar : native; }

    fs::path sidecar_path() const { auto file = path; file += ".json"; return file; }

    void finish_stroke() {
      stroke_owner = nullptr;
      stroke_last.reset();
      stroke_origin.reset();
      stroke_seen.clear();
      stroke_recorded = false;
    }

    void record_edit(TileEdit edit) {
      finish_stroke();
      edit.revision = revision;
      auto &file = edit_file(edit);
      edit.file_revision = file.current;
      push_history(undo, std::move(edit));
      redo.clear();
      revision = ++next_revision;
      file.current = revision;
    }
    // A stroke is one undo step, but every cell it changes is a new revision: the viewport composite and the route
    // check are cached on the revision, so a cell painted without one would stay hidden until the next edit.
    void record_paint(CellEdit cell) {
      if(!stroke_seen.insert(cell.cell).second) return;
      if(!stroke_recorded) {
        TileEdit edit{layer, 0, 0, 0};
        edit.solidity = solid_brush;
        edit.revision = revision;
        edit.file_revision = edit_file(edit).current;
        push_history(undo, std::move(edit));
        redo.clear();
        stroke_recorded = true;
      }
      revision = ++next_revision;
      edit_file(undo.back()).current = revision;
      undo.back().cells.push_back(cell);
      save_error.clear();
    }

    TilePreview tiles;
    fs::path path;
    std::string display_path;
    std::string tileset, metadata_error, save_error;
    std::optional<std::string> sidecar_original;
    sdk::TilesetDescriptor::Properties tile_properties;
    std::vector<sdk::TerrainSet> terrains;
    std::optional<sdk::TerrainSet> terrain_brush;
    uint8_t terrain_color = 0;
    std::string terrain_error;
    std::string new_layer, layer_error;
    size_t number_owner = SIZE_MAX;
    std::string preferred_tileset;
    std::vector<TileEdit> undo, redo;
    uint64_t revision = 0, next_revision = 0;
    uint64_t load_revision = 0;
    size_t layer = 0;
    int64_t brush = -1; // Stable native ref, with a separate negative no-brush sentinel.
    TileStamp stamp;
    enum class Tool { Pencil, Rectangle, Fill } tool = Tool::Pencil;
    std::optional<blit::Point> stroke_origin; // First dab, even when it did not change a cell.
    std::optional<std::pair<int, int>> drag_start, pick_start; // Rectangle and right-drag pick corners, in cells.
    std::vector<std::pair<blit::Point,blit::TileRef>> flood_region;
    std::optional<sdk::SolidOverride> solid_brush;
    ScenePreview *stroke_owner = nullptr;
    std::set<uint64_t> stroke_seen;
    std::optional<blit::Point> stroke_last;
    int stroke_frame = -1;
    bool stroke_recorded = false;
    bool sidecar_writable = false;
    bool loaded = false, paint = false, paint_initialized = false, writable = false;
  };

  namespace {
    constexpr int scene_file_limit = 1024 * 1024;
    constexpr int map_sidecar_limit = 16 * 1024 * 1024;

    fs::path scene_path(const fs::path &root, std::string_view path) {
      return resolve_project_file(root, fs::u8path(path), true);
    }

    bool read_text(const fs::path &path, std::string &text, size_t limit = scene_file_limit) {
      return read_file_limited(path, limit, text);
    }

    struct SceneFiles {
      const fs::path &root;
      std::deque<std::string> contents; // The parser borrows each file until parsing completes.
      std::vector<std::pair<std::string, std::string>> originals;

      static bool read(void *context, std::string_view path, std::string_view &text) {
        auto &files = *static_cast<SceneFiles *>(context);
        auto &buffer = files.contents.emplace_back();
        if(!read_text(scene_path(files.root, path), buffer)) return false;
        files.originals.emplace_back(std::string(path), buffer);
        text = buffer;
        return true;
      }
    };
    std::string scene_diagnostic(const sdk::SceneError &error) {
      return std::string(error.file) + ':' + std::to_string(error.line) + ": " + error.message;
    }

    const std::string *exported_default(const nlohmann::json &registry, const char *type, const char *field) {
      const auto defaults = registry.find("defaults");
      if(defaults == registry.end()) return nullptr;
      const auto component = defaults->find(type);
      if(component == defaults->end()) return nullptr;
      const auto value = component->find(field);
      return value == component->end() ? nullptr : value->get_ptr<const std::string *>();
    }

    const sdk::FieldInfo *typed_field(const sdk::ComponentInfo &type, const char *name, sdk::FieldType kind) {
      const auto *field = sdk::find_field(type, name);
      return field && field->type == kind ? field : nullptr;
    }

    const char *field_default(const nlohmann::json &registry, const sdk::ComponentInfo &type,
                              const sdk::FieldInfo &field, char (&buffer)[sdk::max_value_text]) {
      if(const auto *value = exported_default(registry, type.name, field.name)) return value->c_str();
      const auto *native = sdk::find_component(type.name);
      const auto *native_field = native ? sdk::find_field(*native, field.name) : nullptr;
      const auto *bytes = native ? static_cast<const char *>(sdk::builtin_component_defaults(*native)) : nullptr;
      if(bytes && native_field && native_field->type == field.type &&
         sdk::format_value(field.type, bytes + native_field->offset, buffer, sizeof(buffer)) >= 0) return buffer;
      // An Entity default is always null: no live entity exists when a component's defaults are compiled.
      return field.type == sdk::FieldType::Entity ? null_entity_reference.data() : nullptr;
    }

    struct DoorFields {
      explicit DoorFields(const sdk::ComponentInfo &type) {
        if(std::string_view(type.name) != "Door") return;
        scene = sdk::find_field(type, "scene");
        if(scene && !sdk::text_field_size(scene->type)) scene = nullptr;
        arrival = typed_field(type, "arrival", sdk::FieldType::String);
      }
      bool has(const sdk::FieldInfo &field) const { return scene == &field || arrival == &field; }
      int scene_capacity() const { return scene ? sdk::text_field_size(scene->type) : 0; }
      uint8_t display_index(const sdk::ComponentInfo &type, uint8_t index) const {
        if(!scene || !arrival || scene < arrival) return index;
        const auto *field = type.fields + index;
        if(field == scene) return static_cast<uint8_t>(arrival - type.fields);
        if(field == arrival) return static_cast<uint8_t>(scene - type.fields);
        return index;
      }
      const sdk::FieldInfo *scene = nullptr, *arrival = nullptr;
    };



    bool is_collision_category(const sdk::ComponentInfo &type, const sdk::FieldInfo &field) {
      return std::string_view(type.name) == "BoxCollider2D" &&
             std::string_view(field.name) == "category" && field.type == sdk::FieldType::UInt32;
    }

    const char *collision_category_label(const std::vector<std::string> &labels, const char *value) {
      uint32_t index;
      if(!sdk::parse_value(sdk::FieldType::UInt32, value, &index) || index >= labels.size() || labels[index].empty())
        return nullptr;
      return labels[index].c_str();
    }

    std::optional<uint32_t> pick_collision_category(const std::vector<std::string> &labels,const char *value,float trailing_width=0.0f) {
      if(std::none_of(labels.begin(),labels.end(),[](const auto &label) {return !label.empty();})) return {};
      const auto *label=collision_category_label(labels,value);
      std::optional<uint32_t> selected;
      ImGui::SetNextItemWidth(std::max(0.0f,ImGui::GetContentRegionAvail().x-trailing_width));
      if(ImGui::BeginCombo("##category",label?label:"Choose named category")) {
        for(uint32_t i = 0; i < labels.size(); ++i) {
          if(labels[i].empty()) continue;
          ImGui::PushID(static_cast<int>(i));
          if(ImGui::Selectable(labels[i].c_str(), label == labels[i].c_str())) selected = i;
          ImGui::PopID();
        }
        ImGui::EndCombo();
      }
      return selected;
    }

    bool is_collision_mask(const sdk::ComponentInfo &type, const sdk::FieldInfo &field) {
      return std::string_view(type.name) == "BoxCollider2D" &&
             std::string_view(field.name) == "mask" && field.type == sdk::FieldType::UInt32;
    }

    // One checkbox per category bit: named categories first (their number when unnamed), the remaining bits
    // folded away, then All and None. Uses the same labels as pick_collision_category.
    std::optional<uint32_t> pick_collision_mask(const std::vector<std::string> &labels, const char *value) {
      uint32_t mask = UINT32_MAX;
      sdk::parse_value(sdk::FieldType::UInt32, value, &mask);
      std::optional<uint32_t> chosen;
      const auto &style = ImGui::GetStyle();
      const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
      const auto checkboxes = [&](uint32_t first, uint32_t end) {
        for(uint32_t i = first; i < end; ++i) {
          char number[4];
          std::snprintf(number, sizeof(number), "%u", i);
          const char *label = i < labels.size() && !labels[i].empty() ? labels[i].c_str() : number;
          const float width = ImGui::GetFrameHeight() + style.ItemInnerSpacing.x + ImGui::CalcTextSize(label, nullptr, true).x;
          if(i > first && ImGui::GetItemRectMax().x + style.ItemSpacing.x + width <= right) ImGui::SameLine();
          ImGui::PushID(static_cast<int>(i));
          bool detected = mask & (uint32_t{1} << i);
          if(ImGui::Checkbox(label, &detected)) chosen = detected ? mask | (uint32_t{1} << i) : mask & ~(uint32_t{1} << i);
          ImGui::SetItemTooltip("Detect boxes in category %u.", i);
          ImGui::PopID();
        }
      };
      const auto named = static_cast<uint32_t>(std::min<size_t>(labels.size(), 32));
      checkboxes(0, named);
      if(named < 32 && ImGui::TreeNode("##other categories", named ? "Categories %u-31" : "Categories 0-31", named)) {
        checkboxes(named, 32);
        ImGui::TreePop();
      }
      if(compact_button("All")) chosen = UINT32_MAX;
      ImGui::SetItemTooltip("Detect every category.");
      ImGui::SameLine();
      if(compact_button("None")) chosen = 0;
      ImGui::SetItemTooltip("Detect no category.");
      return chosen;
    }

    enum class SpriteField { Other, Asset, Clip };

    SpriteField sprite_field(const sdk::ComponentInfo &type, const sdk::FieldInfo &field) {
      if(std::string_view(type.name) != "Sprite") return SpriteField::Other;
      if(field.type == sdk::FieldType::Path && std::string_view(field.name) == "asset") return SpriteField::Asset;
      if(field.type == sdk::FieldType::String && std::string_view(field.name) == "clip") return SpriteField::Clip;
      return SpriteField::Other;
    }

    template<class Options> std::optional<std::string_view> pick_string(const char *blank,const char *value,
      Options options,int capacity=0,float trailing_width=0.0f) {
      std::optional<std::string_view> selection;
      ImGui::SetNextItemWidth(std::max(0.0f,ImGui::GetContentRegionAvail().x-trailing_width));
      if(ImGui::BeginCombo("##reference value", nullptr, ImGuiComboFlags_CustomPreview)) {
        if(ImGui::Selectable(blank, !*value)) selection = "";
        if(!*value) ImGui::SetItemDefaultFocus();
        bool too_long = false;
        const auto option = [&](const std::string &name) {
          if(capacity && name.size() >= static_cast<size_t>(capacity)) { too_long = true; return; }
          ImGui::PushID(&name);
          const bool selected = name == value;
          if(literal_selectable("##option", name.c_str(), selected)) selection = name;
          ImGui::SetItemTooltip("%s", name.c_str());
          if(selected) ImGui::SetItemDefaultFocus();
          ImGui::PopID();
        };
        options(option);
        if(too_long) ImGui::TextDisabled("Entries over %d UTF-8 bytes are omitted.", capacity - 1);
        ImGui::EndCombo();
      }
      if(ImGui::BeginComboPreview()) {
        ImGui::TextUnformatted(*value ? value : blank);
        ImGui::EndComboPreview();
      }
      return selection;
    }

    std::optional<std::string_view> pick_sprite(Documents &documents,SpriteField field,const char *value,
      const sdk::SpriteClips *descriptor,float trailing_width=0.0f) {
      const bool asset = field == SpriteField::Asset;
      const char *blank = asset ? "No sprite asset (blank value)" : "Use descriptor default (blank)";
      return pick_string(blank, value, [&](const auto &option) {
        if(asset) {
          if(ImGui::IsWindowAppearing()) documents.refresh_files();
          for(const auto &name : documents.sprite_stems()) option(name);
          if(documents.sprite_stems().empty()) ImGui::TextDisabled("No .sprite.json descriptors found.");
        } else if(descriptor) {
          for(const auto &entry : descriptor->clips) option(entry.first);
        } else ImGui::TextDisabled("Choose a valid sprite descriptor to list clips.");
      },asset?sdk::path_field_size:sdk::string_field_size,trailing_width);
    }

    // The one picker for every FieldType::Entity field: None, then each placed entity in the document. A value naming
    // no placed entity stays visible as missing until replaced or cleared. Returns scene text only when it changes.
    std::optional<std::string> pick_entity_reference(const sdk::SceneDocument &scene,const char *label,const char *value,
      uint32_t exclude,float trailing_width) {
      const auto current=resolve_entity_reference(scene,value);
      using State=EntityReference::State;
      std::optional<std::string> selection;
      const float label_width=ImGui::CalcTextSize(label,nullptr,true).x;
      ImGui::SetNextItemWidth(std::max(0.0f,ImGui::GetContentRegionAvail().x-trailing_width-
        (label_width>0.0f?label_width+ImGui::GetStyle().ItemInnerSpacing.x:0.0f)));
      if(ImGui::BeginCombo(label,nullptr,ImGuiComboFlags_CustomPreview)) {
        if(ImGui::Selectable("None",current.state==State::None) && current.state!=State::None)
          selection=std::string(null_entity_reference);
        if(current.state==State::None) ImGui::SetItemDefaultFocus();
        for(uint32_t p=0;p<scene.objects().size();++p) {
          const auto &candidate=scene.objects()[p];
          if(candidate.prefab || p==exclude) continue;
          const auto reference=entity_reference_value(candidate.key);
          const bool selected=current.object==p;
          ImGui::PushID(static_cast<int>(p));
          if(literal_selectable("##entity",reference.c_str(),selected) && !selected) selection=reference;
          if(selected) ImGui::SetItemDefaultFocus();
          ImGui::SetItemTooltip("%s · %s",*candidate.name?candidate.name:candidate.key,scene.sources()[candidate.source].path);
          ImGui::PopID();
        }
        ImGui::EndCombo();
      }
      if(ImGui::BeginComboPreview()) {
        if(current.state==State::None) ImGui::TextUnformatted("None");
        else if(current.state==State::Placed) ImGui::TextUnformatted(value);
        else ImGui::Text("%s (missing)",value);
        ImGui::EndComboPreview();
      }
      return selection;
    }

    void describe_clip(const char *value, const sdk::SpriteClips *descriptor) {
      if(!descriptor) {
        if(*value) ImGui::TextWrapped("Cannot resolve this clip without a valid sprite descriptor.");
      } else if(*value) {
        if(descriptor->clips.find(value) == descriptor->clips.end())
          ImGui::TextWrapped("Clip not found in the effective sprite descriptor.");
      } else if(descriptor->clips.empty()) ImGui::TextDisabled("Blank uses cell 0.");
      else {
        const auto &name = descriptor->clips.begin()->first;
        if(name.size() < sdk::string_field_size) ImGui::TextDisabled("Blank uses the first clip: %s", name.c_str());
        else ImGui::TextDisabled("Blank uses the first clip in the descriptor.");
      }
    }
  }

  void MapDocuments::finish_frame() {
    for(auto &[path,document]:documents_) document->tiles.finish_frame();
    for(auto &[path, document] : documents_)
      if(document->stroke_owner && ((!ImGui::IsMouseDown(ImGuiMouseButton_Left) && !ImGui::IsMouseReleased(ImGuiMouseButton_Left)) ||
          document->stroke_frame < ImGui::GetFrameCount() - 1 || ImGui::GetIO().AppFocusLost))
        document->finish_stroke();
    retired_images_.clear();
    for(auto it = documents_.begin(); it != documents_.end();) {
      if(it->second.use_count() == 1) it = documents_.erase(it);
      else ++it;
    }
  }

  void MapDocuments::retire_image(PreviewImage image) {
    // Earlier panels can have queued ImGui commands using the old texture.
    if(image.texture) retired_images_.push_back(std::move(image));
  }

  ScenePreview::ScenePreview(std::string path, SDL_Renderer *renderer, MapDocuments &maps, ThreeDPreviewContext *three_d_context)
    : map_only_(fs::u8path(path).extension() == ".map"), path_(std::move(path)), renderer_(renderer), three_d_context_(three_d_context), maps_(maps) {
    auto map_path = fs::u8path(path_).lexically_normal();
    map_path.replace_extension(".map");
    if(!maps_.root_.empty() && !map_path.has_root_path()) {
      std::error_code error;
      const auto canonical = fs::weakly_canonical(maps_.root_ / map_path, error);
      const auto relative = canonical.lexically_relative(maps_.root_);
      if(!error && !relative.empty() && *relative.begin() != "..") map_path = relative;
    }
    auto &entry = maps_.documents_[map_path];
    if(!entry) entry = std::make_shared<MapDocument>(std::move(map_path));
    map_ = entry;
    if(map_only_ && !map_->paint_initialized) {
      map_->paint_initialized = true;
      map_->paint = true;
    }
  }

  ScenePreview::~ScenePreview() {
    if(owns_paint_stroke()) finish_paint_stroke();
#ifndef __EMSCRIPTEN__
    if(three_d_context_) three_d_context_->forget_scene(this);
#endif
  }

  bool ScenePreview::depends_on(const fs::path &file) const {
    for(const auto &source : scene_.sources()) {
      std::error_code error;
      if(fs::equivalent(maps_.root_ / fs::u8path(source.path), file, error) && !error) return true;
    }
    const auto matches=[&](std::string_view name) {std::error_code error;return !name.empty() && fs::equivalent(maps_.root_/fs::u8path(name),file,error) && !error;};
    if(matches(map_->tileset)) return true;
    for(const auto &page:tiles().data().pages) if(matches(page.image)) return true;
    if(tiles().map()) for(const auto &binding:tiles().map()->tilesets) if(matches(binding.source)) return true;
    return false;
  }

  const std::string &ScenePreview::tileset_path() const { return map_->tileset; }
  TilePreview &ScenePreview::tiles() { return map_->tiles; }
  const TilePreview &ScenePreview::tiles() const { return map_->tiles; }
  bool ScenePreview::paint_mode() const { return !three_d() && tiles().map() && map_->paint; }
  bool ScenePreview::animating() const {
    return !three_d() && ((tiles().map() && !tiles().animations().empty()) || effects_frame_ >= ImGui::GetFrameCount() - 1);
  }
  bool ScenePreview::dirty(bool map) const {
    return map ? map_->native.dirty() || map_->sidecar.dirty() : revision_ != saved_revision_ || pending_drafts();
  }
  bool ScenePreview::native_map_dirty() const {return map_->native.dirty();}
  bool ScenePreview::map_sidecar_dirty() const {return map_->sidecar.dirty();}

  bool ScenePreview::edit_scene_field(uint32_t object,uint16_t component,uint8_t member,const std::string_view *value) {
    // A caller may be pinning a value borrowed from the document being edited.
    const std::string owned=value?std::string(*value):std::string{};
    const std::string_view text=owned;const auto *input=value?&text:nullptr;
    bool ok=false;
#ifndef __EMSCRIPTEN__
    const auto *type=scene_.type(component);const std::string_view name=type?type->name:"";
    if(three_d_context_ && three_d() && type && member<type->field_count && name=="Parent3D" &&
       std::string_view(type->fields[member].name)=="parent") {
      uint32_t parent=sdk::scene_end;
      if(input) {
        const auto target=resolve_entity_reference(scene_,text);
        if(target.state==EntityReference::State::Missing) {notice_="Parent3D target is not a placed entity in this scene.";return false;}
        parent=target.object;
      }
      ok=reparent_entity(object,parent,input==nullptr);
    } else if(three_d_context_ && name.size()>=2 && name.substr(name.size()-2)=="3D")
      ok=input?commit_three_d(object,name,{{type->fields[member].name,owned}}):reset_three_d(object,component,member);
    else
#endif
      ok=edit([&](auto &error) {return scene_.edit_field(object,component,member,input,error);});
    if(ok) {
      const auto found=inline_fields_.find({object,component,member});
      if(found!=inline_fields_.end()) {
        if(input) found->second.value=found->second.original=owned;
        else found->second.value=found->second.original;
        found->second.error.clear();
      }
    }
    return ok;
  }
#ifndef __EMSCRIPTEN__
  bool ScenePreview::reparent_entity(uint32_t object,uint32_t parent,bool reset_parent) {
    if(!three_d_context_ || !three_d() || !writable_ || object>=scene_.objects().size() ||
       scene_.objects()[object].prefab || scene_.objects()[object].source!=0) {
      notice_="Only editable 3D scene entities can be reparented.";return false;
    }
    if(parent!=sdk::scene_end && (parent>=scene_.objects().size() || scene_.objects()[parent].prefab)) {
      notice_="Choose a placed entity as the new parent.";return false;
    }
    if(pending_drafts()) {notice_="Apply or discard inspector edits before reparenting.";return false;}
    const auto complete_reparent=[&](bool ok) {
      if(ok) {selected_=object;expand_parent_once_=parent;}
      return ok;
    };

    const sdk::ComponentInfo *parent_type=nullptr,*transform_type=nullptr;
    for(uint16_t id=0;id<type_count_;++id) {
      const auto *type=scene_.type(id);if(!type) continue;
      if(std::string_view(type->name)=="Parent3D") parent_type=type;
      else if(std::string_view(type->name)=="Transform3D") transform_type=type;
    }
    const auto *parent_field_info=parent_type?sdk::find_field(*parent_type,"parent"):nullptr;
    if(!parent_type || !parent_field_info || !transform_type) {notice_="Parent3D and Transform3D metadata are required.";return false;}
    const uint8_t parent_field=static_cast<uint8_t>(parent_field_info-parent_type->fields);
    const auto field_value=[&](uint32_t index,uint16_t component,uint8_t field)->std::optional<std::string_view> {
      if(index>=scene_.objects().size()) return std::nullopt;
      const auto &entry=scene_.objects()[index];
      for(uint32_t c=entry.first_component;c!=sdk::scene_end;c=scene_.component(c).next) if(scene_.component(c).type==component)
        for(uint32_t f=scene_.component(c).first_field;f!=sdk::scene_end;f=scene_.field(f).next)
          if(scene_.field(f).field==field) return std::string_view(scene_.field(f).value);
      return std::nullopt;
    };
    const auto inherited_parent=[&](uint32_t index)->std::string_view {
      const auto *prefab=prefab_for(scene_.objects()[index]);
      if(prefab) for(uint32_t i=0;i<scene_.objects().size();++i) if(&scene_.objects()[i]==prefab)
        if(const auto value=field_value(i,parent_type->id,parent_field)) return *value;
      return "null";
    };
    const auto effective_parent=[&](uint32_t index)->std::string_view {
      if(const auto value=field_value(index,parent_type->id,parent_field)) return *value;
      return inherited_parent(index);
    };
    const auto resolve_parent=[&](std::string_view reference) {
      if(reference.empty() || reference=="null") return sdk::scene_end;
      if(reference.front()=='@') reference.remove_prefix(1);
      for(uint32_t i=0;i<scene_.objects().size();++i)
        if(!scene_.objects()[i].prefab && reference==scene_.objects()[i].key) return i;
      return sdk::scene_end;
    };

    const auto local_reference=field_value(object,parent_type->id,parent_field);
    const std::string_view current_reference=effective_parent(object);
    uint32_t current_parent=resolve_parent(current_reference);
    if(!current_reference.empty() && current_reference!="null" && current_parent==sdk::scene_end) {
      notice_="The current Parent3D target is missing.";return false;
    }
    if(reset_parent) {
      if(!local_reference) return complete_reparent(true);
      const auto inherited=inherited_parent(object);
      parent=resolve_parent(inherited);
      if(inherited!="null" && parent==sdk::scene_end) {notice_="The inherited Parent3D target is missing.";return false;}
    }
    if(parent!=sdk::scene_end && parent==object) {notice_="An entity cannot parent itself.";return false;}
    if(parent==current_parent) {
      if(!reset_parent) return complete_reparent(true);
      return complete_reparent(edit([&](auto &error) {
        return scene_.edit_field(object,parent_type->id,parent_field,nullptr,error) &&
               validate_three_d_edit(object,"Parent3D",error,true);
      }));
    }

    if(parent!=sdk::scene_end) {
      uint32_t cursor=parent,guard=0;
      while(cursor!=sdk::scene_end && guard++<scene_.objects().size()) {
        if(cursor==object) {notice_="Cannot reparent an entity beneath itself or one of its descendants.";return false;}
        const auto next_reference=effective_parent(cursor);
        const uint32_t next=resolve_parent(next_reference);
        if(next_reference!="null" && !next_reference.empty() && next==sdk::scene_end) {notice_="An existing Parent3D target is missing.";return false;}
        cursor=next;
      }
      if(cursor!=sdk::scene_end) {notice_="Cannot reparent into a cyclic hierarchy.";return false;}
    }

    sdk::Affine3D world,parent_world{};
    if(!prepared_world_transform(object,world) ||
       (parent!=sdk::scene_end && !prepared_world_transform(parent,parent_world))) {
      notice_="Cannot preserve world pose because a Transform3D world matrix is unavailable.";return false;
    }
    sdk::Transform3D local;
    if(!local_transform_for_world_pose(world,parent_world,local)) {
      notice_="Cannot keep the world pose: the new local transform would require shear, reflection, or a singular scale.";
      return false;
    }
    const std::pair<const char *,float> fields[]={{"x",local.x},{"y",local.y},{"z",local.z},
      {"rotation_x",local.rotation_x},{"rotation_y",local.rotation_y},{"rotation_z",local.rotation_z},{"rotation_w",local.rotation_w},
      {"scale_x",local.scale_x},{"scale_y",local.scale_y},{"scale_z",local.scale_z}};
    std::vector<std::pair<std::string,std::string>> values;
    values.reserve(sizeof(fields)/sizeof(fields[0]));
    for(const auto &[name,value]:fields) {
      char text[sdk::max_value_text];
      if(sdk::format_value(sdk::FieldType::Float,&value,text,sizeof(text))<0) {notice_="Cannot format the preserved Transform3D.";return false;}
      values.emplace_back(name,text);
    }
    const std::string parent_value=parent==sdk::scene_end?"null":std::string("@")+scene_.objects()[parent].key;
    return complete_reparent(edit([&](sdk::SceneError &error) {
      if(!write_three_d_fields(object,"Transform3D",values,error)) return false;
      if(reset_parent) {
        if(!scene_.edit_field(object,parent_type->id,parent_field,nullptr,error)) return false;
      } else {
        const std::string_view reference=parent_value;
        if(!scene_.edit_field(object,parent_type->id,parent_field,&reference,error)) return false;
      }
      return validate_three_d_edit(object,"Parent3D",error,true);
    }));
  }
#endif
  size_t ScenePreview::pending_fields() const {
    size_t count=0;
    for(const auto &[id,field]:inline_fields_) if(field.pending()) ++count;
    return count;
  }

  bool ScenePreview::apply_fields() {
    for(auto &[id,field]:inline_fields_) {
      if(!field.pending()) continue;
      const auto [object,component,member]=id;
      if(object>=scene_.objects().size() || field.key!=scene_.objects()[object].key) {
        notice_="Field target changed. Discard its edits before continuing.";return false;
      }
      std::string normalized;std::string_view text=field.value;
      const auto *type=scene_.type(component);
      if(type && member<type->field_count && !type->fields[member].choice_count) {
        const auto field_type=type->fields[member].type;
        if(field_type==sdk::FieldType::Float || field_type==sdk::FieldType::Int32 || field_type==sdk::FieldType::UInt32) {
          if(!normalize_numeric_expression(field_type,field.value,normalized)) {
            field.error="Invalid numeric value or expression for this field.";return false;
          }
          text=normalized;
        }
      }
      if(!edit_scene_field(object,component,member,&text)) {
        field.error=notice_;return false;
      }
      field.value=field.original=text;field.error.clear();
    }
    return true;
  }
  bool ScenePreview::can_history(bool map, bool redo) const {
    return map ? !(redo ? map_->redo : map_->undo).empty() : !(redo ? redo_ : undo_).empty();
  }

  void ScenePreview::select_brush(int64_t tile) {
    if(tile>=0 && uint64_t(tile)<=UINT32_MAX && tiles().has_tile(blit::TileRef(tile))) select_stamp(TileStamp::single(blit::TileRef(tile)));
  }

  blit::TileRef ScenePreview::tileset_first_ref() const {
    if(tiles().map()) for(const auto &set:tiles().map()->tilesets) if(set.source==map_->tileset) return set.first_ref;
    return 1;
  }
  void ScenePreview::select_tileset_stamp(const TileStamp &local) {
    auto stamp=local;const auto first=tileset_first_ref();
    for(auto &tile:stamp.tiles) if(tile) {const auto ref=uint64_t(tile)+first-1;if(ref>UINT32_MAX) {notice_="Tileset reference is outside this map's native range.";return;}tile=blit::TileRef(ref);}
    select_stamp(stamp);
  }
  void ScenePreview::select_tileset_terrain(const sdk::TerrainSet &local,uint8_t color,bool refresh) {
    auto set=local;const auto first=tileset_first_ref();
    for(auto &tile:set.tiles) tile.cell+=first-1;for(auto &entry:set.colors) if(entry.cell) entry.cell+=first-1;
    if(refresh) refresh_terrain_brush(set);else select_terrain_brush(set,color);
  }

  void ScenePreview::select_stamp(const TileStamp &stamp) {
    if(!tiles().map() || stamp.width <= 0 || stamp.height <= 0 || stamp.tiles.size() != size_t(stamp.width) * stamp.height ||
       std::any_of(stamp.tiles.begin(), stamp.tiles.end(), [&](blit::TileRef tile) { return !tiles().has_tile(tile); })) return;
    finish_paint_stroke();
    map_->stamp = stamp;
    map_->brush = stamp.at(0, 0);
    map_->solid_brush.reset();
    map_->terrain_brush.reset();
    map_->terrain_error.clear();
  }

  void ScenePreview::refresh_terrain_brush(const sdk::TerrainSet &set) {
    if(!tiles().map() || !map_->terrain_brush || map_->terrain_brush->name != set.name) return;
    finish_paint_stroke();
    map_->terrain_brush = set;
    if(map_->terrain_color > set.colors.size()) map_->terrain_color = 0;
    map_->terrain_error.clear();
  }

  void ScenePreview::select_terrain_brush(const sdk::TerrainSet &set, uint8_t color) {
    if(!tiles().map() || color > set.colors.size()) return;
    finish_paint_stroke();
    map_->terrain_brush = set;
    map_->terrain_color = color;
    map_->brush = -1;
    map_->solid_brush.reset();
    map_->terrain_error.clear();
  }

  int64_t ScenePreview::selected_brush() const { return tiles().map() ? map_->brush : -1; }

  void ScenePreview::invalidate_maps() { finish_paint_stroke(); map_->loaded = false; }

  void ScenePreview::prepare_map(const Project &project) {
    // Preparation is shared with native playback and the browser authoring path.
    if(!map_->loaded) refresh_layers(project);
  }

  uint64_t ScenePreview::map_revision() const {return map_->revision^(map_->load_revision*0x9e3779b97f4a7c15ull);}

  void ScenePreview::discard_map(const Project &project) {
    finish_paint_stroke();
    tiles().retire_images(maps_.retired_images_);
    MapDocument fresh(map_->path);
    fresh.paint = map_->paint;
    fresh.paint_initialized = map_->paint_initialized;
    fresh.solid_brush = map_->solid_brush;
    fresh.load_revision = map_->load_revision;
    *map_ = std::move(fresh);
    prepare_map(project);
  }

  void ScenePreview::reload(const Project &project) {
    discard_drafts();
    entity_group_key_.clear();entity_group_draft_.clear();entity_group_error_.clear();
    inline_fields_.clear();
    inspector_scroll_pending_=false;
    selected_prefab_ = sdk::scene_end;
    loaded_ = true;
    error_.clear();
    notice_.clear();
    saved_notice_until_ = 0;
    writable_ = false;
    undo_.clear();
    redo_.clear();
    revision_ = saved_revision_ = next_revision_ = 0;
#ifndef __EMSCRIPTEN__
    rename_epoch_ = ++next_rename_epoch_;
    rename_request_.reset();
#endif
    source_originals_.clear();
    route_revision_.reset();
    markers_dirty_ = true;
    ++three_d_epoch_;
    for(auto &entry : sprite_previews_) maps_.retire_image(std::move(entry.second.image));
    sprite_previews_.clear();
    door_destinations_.clear();
    // A reloaded scene restarts its effects and rereads their files.
    effect_players_.clear();
    effect_assets_.clear();
    selected_ = dragging_ = sdk::scene_end;
    add_component_type_ = UINT16_MAX;
    try {
      collision_categories_ = project.collision_categories();
      const auto &path = project.registry();
      std::ifstream input(project.root() / fs::u8path(path));
      if(!input) throw std::runtime_error("Missing " + path + ". Build the project's component registry target and reload.");
      registry_ = nlohmann::json::parse(input);
      type_count_ = read_scene_metadata(registry_, types_, fields_, choices_);
      sdk::SceneDocument candidate(scene_authoring_limits(types_.data(), type_count_));
      SceneFiles files{project.root(), {}};
      sdk::SceneError error;
      if(!sdk::read_scene_authoring(candidate, path_, {&files, SceneFiles::read}, error, types_.data(), type_count_)) {
        error_ = scene_diagnostic(error);
        if(std::string_view(error.message) == "cannot read scene include") error_ += " (Check the included project file.)";
        return;
      }
      auto associated=sdk::native_scene_map(candidate,[&](std::string_view name)->std::string_view {
        for(const auto &[path,text]:files.originals) if(path==name) return text;
        throw std::runtime_error("Scene source snapshot is unavailable: "+std::string(name));
      },[&](std::string_view name) {return !scene_path(project.root(),name).empty();});
      auto map_path=associated.empty()?fs::u8path(path_).replace_extension(".map"):fs::u8path(associated);
      map_path=map_path.lexically_normal();
      if(map_->path!=map_path) {
        if(dirty(true)) throw std::runtime_error("Save or revert the current map before changing this scene's native map association: "+map_->path.generic_u8string());
        auto &document=maps_.documents_[map_path];if(!document) document=std::make_shared<MapDocument>(map_path);map_=document;
      }
      scene_.restore_from(candidate);
      original_ = std::move(files.contents.front());
      source_originals_ = std::move(files.originals);
      three_d_ = false;
      for(const auto &object : scene_.objects()) {
        for(auto i = object.first_component; i != sdk::scene_end; i = scene_.component(i).next) {
          const auto *type = scene_.type(scene_.component(i).type);
          if(type && (std::string_view(type->name) == "Transform3D" || std::string_view(type->name) == "MeshRenderer3D" ||
                      std::string_view(type->name) == "Camera3D" || std::string_view(type->name) == "Light3D" ||
                      std::string_view(type->name) == "Sprite3D" || std::string_view(type->name) == "Ui3D")) three_d_ = true;
        }
      }
      const auto relative = fs::u8path(path_);
      // Edit only a real, authored root file; never follow aliases for writes.
      writable_ = *relative.begin() != "generated" && scene_path(project.root(), path_) == project.root() / relative;
    } catch(const std::exception &error) { error_ = error.what(); }
  }

  void ScenePreview::save(const Project &project) {
    try {
      if(pending_drafts()) throw std::runtime_error("An inspector edit was rejected: correct it or press Discard edits in Entities / Prefabs before saving.");
      const auto path = project.root() / fs::u8path(path_);
      const auto unchanged = [&] {
        std::string current;
        return scene_path(project.root(), path_) == path && read_text(path, current) && current == original_;
      };
      const std::string changed = "Scene changed on disk. Discard and reload before saving again.";
      if(!unchanged()) throw std::runtime_error(changed);
      std::string output(scene_file_limit, '\0');
      const int size = sdk::write_scene(scene_, output.data(), scene_file_limit);
      if(size < 0) throw std::runtime_error("Could not serialize scene within the file size limit.");
      output.resize(static_cast<size_t>(size));
      publish_file(path, output, unchanged, changed);
      original_ = std::move(output);
      if(!source_originals_.empty()) source_originals_.front().second = original_;
      saved_revision_ = revision_;
      notice_.clear();
      saved_notice_until_ = ImGui::GetTime() + 3.0;
    } catch(const std::exception &error) { notice_ = error.what(); }
  }

  std::string_view ScenePreview::saved_notice() const {
    return ImGui::GetTime() < saved_notice_until_ && !dirty(false) ? "Scene saved." : std::string_view();
  }

#ifndef __EMSCRIPTEN__
  struct ScenePreview::RenameState {
    std::unique_ptr<const sdk::SceneDocument> document, exchange;
    std::vector<Revision> undo, redo;
    std::vector<std::pair<std::string, std::string>> sources;
    std::string original;
    uint32_t selection = sdk::scene_end;
    uint64_t revision = 0, next_revision = 0, saved_revision = 0, epoch = 0;
  };

  std::vector<SceneRenameFile> ScenePreview::prepare_key_rename(const Project &project,
      const std::vector<std::string> &scenes, const SceneRenameTarget &target, std::string_view replacement) const {
    if(!loaded_ || !error_.empty()) throw std::runtime_error("Load a valid scene and component registry before renaming.");
    return prepare_scene_rename(project.root(), scenes, types_.data(), type_count_, target, replacement);
  }

  void ScenePreview::validate_key_rename(const Project &project, const std::vector<std::string> &scenes,
      const std::vector<SceneRenameFile> &files, bool undo) const {
    if(!loaded_ || !error_.empty()) throw std::runtime_error("Load a valid scene and component registry before changing rename history.");
    validate_scene_rename(project.root(), scenes, types_.data(), type_count_, files, undo);
  }

  void ScenePreview::check_saved_sources(const Project &project) const {
    if(dirty(false)) throw std::runtime_error("Save scene edits before renaming: " + path_);
    if(!loaded_ || !error_.empty()) throw std::runtime_error("Reload the affected scene before renaming: " + path_);
    for(const auto &source : source_originals_) {
      std::string current;
      if(!read_text(scene_path(project.root(), source.first), current) || current != source.second)
        throw std::runtime_error("Scene source changed on disk: " + source.first + ". Reload its affected views before renaming.");
    }
  }

  std::shared_ptr<ScenePreview::RenameState> ScenePreview::prepare_rename_state(const Project &project,
      const std::vector<SceneRenameFile> &files, const SceneRenameTarget &target, std::string_view replacement, bool undo) {
    check_saved_sources(project);
    auto state = std::make_shared<RenameState>();
    auto document = std::make_unique<sdk::SceneDocument>(scene_authoring_limits(types_.data(), type_count_));
    struct Reader {
      const fs::path &root;
      const std::vector<SceneRenameFile> &files;
      bool undo;
      std::deque<std::string> contents;
      std::vector<std::pair<std::string, std::string>> sources;
      static bool read(void *context, std::string_view path, std::string_view &text) {
        auto &reader = *static_cast<Reader *>(context);
        const auto key = fs::u8path(path).lexically_normal().generic_u8string();
        const auto changed = std::find_if(reader.files.begin(), reader.files.end(), [&](const auto &file) { return file.path == key; });
        auto &content = reader.contents.emplace_back();
        if(changed != reader.files.end()) content = reader.undo ? changed->before : changed->after;
        else if(!read_text(scene_path(reader.root, path), content)) return false;
        reader.sources.emplace_back(std::string(path), content);
        text = content;
        return true;
      }
    } reader{project.root(), files, undo, {}, {}};
    sdk::SceneError error;
    if(!sdk::read_scene_authoring(*document, path_, {&reader, Reader::read}, error, types_.data(), type_count_))
      throw std::runtime_error("Cannot refresh renamed view: " + scene_diagnostic(error));
    state->document = document->snapshot_copy();
    state->original = std::move(reader.contents.front());
    state->sources = std::move(reader.sources);
    state->epoch = ++next_rename_epoch_;
    if(selected_ < scene_.objects().size()) {
      const auto &selected = scene_.objects()[selected_];
      const auto source = fs::u8path(scene_.sources()[selected.source].path).lexically_normal().generic_u8string();
      const auto key = selected.prefab == target.prefab && source == target.source && target.key == selected.key
        ? replacement : std::string_view(selected.key);
      const auto &objects = state->document->objects();
      for(uint32_t i = 0; i < objects.size(); ++i) {
        const auto &object = objects[i];
        if(object.prefab == selected.prefab && key == object.key &&
           fs::u8path(state->document->sources()[object.source].path).lexically_normal().generic_u8string() == source) {
          state->selection = i;
          break;
        }
      }
    }
    prepare_rename_exchange(*state);
    return state;
  }

  void ScenePreview::prepare_rename_exchange(RenameState &state) const {
    state.exchange = snapshot().document;
  }

  void ScenePreview::swap_rename_state(RenameState &state) {
    scene_.restore_from(*state.document);
    state.document = std::move(state.exchange);
    undo_.swap(state.undo);
    redo_.swap(state.redo);
    source_originals_.swap(state.sources);
    original_.swap(state.original);
    std::swap(selected_, state.selection);
    std::swap(revision_, state.revision);
    std::swap(next_revision_, state.next_revision);
    std::swap(saved_revision_, state.saved_revision);
    std::swap(rename_epoch_, state.epoch);
    dragging_ = sdk::scene_end;
    add_component_type_ = UINT16_MAX;
    route_revision_.reset();
    ++three_d_epoch_;
    door_destinations_.clear();
    changed(true, {});
  }

  void ScenePreview::draw_rename(uint32_t index) {
    const auto &object = scene_.objects()[index];
    const auto source = fs::u8path(scene_.sources()[object.source].path).lexically_normal().generic_u8string();
    if(compact_button("Rename key...")) rename_request_ = SceneRenameTarget{source, object.key, object.prefab};
    ImGui::SetItemTooltip("Rename %s key '%s' in %s and saved scene references, including closed scenes.",
                          object.prefab ? "prefab" : "entity", object.key, source.c_str());
  }
#endif

  ScenePreview::Revision ScenePreview::snapshot() const {
    return {scene_.snapshot_copy(), selected_, revision_};
  }

  void ScenePreview::undo_or_redo(bool redo) {
    if(pending_drafts()) discard_drafts();
    auto &from = redo ? redo_ : undo_;
    if(from.empty()) return;
    push_history(redo ? undo_ : redo_, snapshot());
    const auto &state = from.back();
    scene_.restore_from(*state.document);
    selected_ = state.selection;
    revision_ = state.id;
    from.pop_back();
    dragging_ = sdk::scene_end;
    changed(true, {});
  }

  void ScenePreview::changed(bool ok, const sdk::SceneError &error) {
    if(ok) {
      markers_dirty_ = true;
      notice_.clear();
    } else notice_ = error.message;
  }

  void ScenePreview::draw_add_object(bool prefab) {
    if(compact_button(prefab ? "Add prefab..." : "Add entity...")) {
      object_key_.clear();base_key_.clear();action_error_.clear();
      ImGui::OpenPopup("New scene object");
    }
    if(!ImGui::BeginPopup("New scene object")) return;
    if(ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    const bool enter = ImGui::InputText("Key", &object_key_, ImGuiInputTextFlags_EnterReturnsTrue);
    if(ImGui::IsItemEdited()) action_error_.clear();
    if(!prefab && ImGui::BeginCombo("Prefab", base_key_.empty() ? "None" : base_key_.c_str())) {
      if(ImGui::Selectable("None", base_key_.empty())) base_key_.clear();
      for(const auto &object : scene_.objects()) if(object.prefab && ImGui::Selectable(object.key, base_key_ == object.key)) base_key_ = object.key;
      ImGui::EndCombo();
    }
    const bool valid=!object_key_.empty() && object_key_.size()<sdk::string_field_size;
    ImGui::BeginDisabled(!valid);
    if((ImGui::Button("Create") || enter) && valid) {
      if(edit([&](auto &error) { return scene_.add_object(object_key_, base_key_, prefab, error); })) {
        (prefab ? selected_prefab_ : selected_) = static_cast<uint32_t>(scene_.objects().size() - 1);
        ImGui::CloseCurrentPopup();
      } else action_error_=notice_;
    }
    ImGui::EndDisabled();ImGui::SameLine();
    if(ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
    if(!action_error_.empty()) ImGui::TextWrapped("%s", action_error_.c_str());
    ImGui::EndPopup();
  }

  const sdk::SceneObject *ScenePreview::prefab_for(const sdk::SceneObject &object) const {
    if(!*object.base) return nullptr;
    const auto &objects = scene_.objects();
    const auto base = std::find_if(objects.begin(), objects.end(), [&](const auto &candidate) {
      return candidate.prefab && std::string_view(candidate.key) == object.base;
    });
    return base != objects.end() ? &*base : nullptr;
  }

  bool ScenePreview::draw_add_component(const fs::path &root, Documents &documents, uint32_t index,
                                        const sdk::ComponentInfo *chosen) {
    if(chosen) {
      add_component_type_ = chosen->id;
      const auto *builtin = sdk::find_component(chosen->name);
      const auto *bytes = builtin ? static_cast<const char *>(sdk::builtin_component_defaults(*builtin)) : nullptr;
      for(uint8_t i = 0; i < chosen->field_count; ++i) {
        const auto &field = chosen->fields[i];
        auto &draft = initial_fields_[i];
        draft = {};
        if(const auto *text = exported_default(registry_, chosen->name, field.name)) draft.default_value = *text;
        if(!draft.default_value && bytes) {
          const auto *native_field = sdk::find_field(*builtin, field.name);
          char value[sdk::max_value_text];
          if(native_field && native_field->type == field.type &&
             sdk::format_value(field.type, bytes + native_field->offset, value, sizeof(value)) >= 0)
            draft.default_value = value;
        }
        if(draft.default_value) draft.value = *draft.default_value;
      }
      notice_.clear();
      ImGui::OpenPopup("Add prefab component");
    }
    // Stay centred and within the window as fields are ticked; the field list scrolls instead.
    ImVec2 max_size(0, 0);
    if(ImGui::IsPopupOpen("Add prefab component")) max_size = center_creation_popup(38.0f, ImGuiCond_Always);
    if(!ImGui::BeginPopup("Add prefab component")) return false;
    const auto *type = scene_.type(add_component_type_);
    if(!type) {
      ImGui::CloseCurrentPopup();
      ImGui::EndPopup();
      return false;
    }
    ImGui::Text("Add %s", type->name);
    if(type->field_count) ImGui::TextDisabled("Check a field to set an initial override.");
    const auto *asset_field = std::string_view(type->name) == "Sprite" ? typed_field(*type, "asset", sdk::FieldType::Path) : nullptr;
    const DoorFields door(*type);
    begin_popup_list("Initial fields", max_size, notice_.empty() ? 0 : 3);
    for(uint8_t position = 0; position < type->field_count; ++position) {
      const auto i = door.display_index(*type, position);
      const auto &field = type->fields[i];
      auto &draft = initial_fields_[i];
      ImGui::PushID(i);
      ImGui::Checkbox(field.name, &draft.enabled);
      ImGui::SameLine();
      if(draft.default_value) {
        const auto &value = *draft.default_value;
        ImGui::TextDisabled("(%s, default: %s)", sdk::field_type_name(field.type), value.empty() ? "\"\"" : value.c_str());
      } else ImGui::TextDisabled("(%s, default unavailable)", sdk::field_type_name(field.type));
      if(draft.enabled) {
        ImGui::Indent();
        const auto picker = sprite_field(*type, field);
        if(picker != SpriteField::Other) {
          const SpritePreview *sprite = nullptr;
          if(asset_field) {
            const auto &asset = initial_fields_[asset_field - type->fields];
            const auto *stem = asset.enabled ? &asset.value : asset.default_value ? &*asset.default_value : nullptr;
            if(stem && stem->size() < sdk::path_field_size && sdk::valid_project_relative_path(*stem))
              sprite = &sprite_descriptor(root, *stem, true);
          }
          const auto *descriptor = sprite && !sprite->descriptor_error ? &sprite->descriptor : nullptr;
          if(picker == SpriteField::Clip) describe_clip(draft.value.c_str(), descriptor);
          else if(sprite && sprite->descriptor_error) ImGui::TextWrapped("%s", sprite->descriptor_error);
          if(const auto value = pick_sprite(documents, picker, draft.value.c_str(), descriptor)) draft.value.assign(*value);
        } else if(door.has(field)) {
          const char *scene = "";
          if(door.scene) {
            const auto &target = initial_fields_[door.scene - type->fields];
            if(target.enabled) scene = target.value.c_str();
            else if(target.default_value) scene = target.default_value->c_str();
          }
          if(const auto value = draw_door_field(root, documents, &field == door.scene, draft.value.c_str(),
                                               scene, door.scene_capacity(), true))
            draft.value.assign(*value);
        } else if(is_collision_category(*type, field)) {
          if(const auto choice = pick_collision_category(collision_categories_, draft.value.c_str()))
            draft.value = std::to_string(*choice);
        } else if(is_collision_mask(*type, field)) {
          if(const auto chosen = pick_collision_mask(collision_categories_, draft.value.c_str()))
            draft.value = std::to_string(*chosen);
        }
        if(field.choice_count) {
          if(const auto choice = pick_field_choice(field, draft.value.c_str())) draft.value = std::to_string(*choice);
        } else if(field.type == sdk::FieldType::Bool) {
          bool checked = false;
          if(draft.value.empty()) draft.value = "false";
          sdk::parse_value(field.type, draft.value.c_str(), &checked);
          if(ImGui::Checkbox("##initial value", &checked)) draft.value = checked ? "true" : "false";
        } else if(!is_collision_mask(*type, field)) {
          ImGui::SetNextItemWidth(ImGui::GetFontSize() * 15);
          ImGui::InputText("##initial value", &draft.value);
        }
        ImGui::Unindent();
      }
      ImGui::PopID();
    }
    ImGui::EndChild();
    const bool attempted = ImGui::Button("Add");
    if(attempted) {
      const char *failed_field = nullptr;
      const bool ok = edit([&](auto &error) {
        if(!scene_.edit_component(index, type->id, true, error)) return false;
        for(uint8_t i = 0; i < type->field_count; ++i) {
          const auto &draft = initial_fields_[i];
          if(!draft.enabled) continue;
          const std::string_view text = draft.value;
          if(!scene_.edit_field(index, type->id, i, &text, error)) {
            failed_field = type->fields[i].name;
            return false;
          }
        }
        return true;
      });
      if(ok) {reveal_component_object_=index;reveal_component_=type->id;ImGui::CloseCurrentPopup();}
      else if(failed_field) notice_ = std::string(failed_field) + ": " + notice_;
    }
    ImGui::SameLine();
    if(ImGui::Button("Cancel")) {
      notice_.clear();
      ImGui::CloseCurrentPopup();
    }
    if(!notice_.empty()) ImGui::TextWrapped("%s", notice_.c_str());
    ImGui::EndPopup();
    return attempted; // A failed transaction can also invalidate the inspector's scene references.
  }

  void ScenePreview::draw_object(const fs::path &root, Documents &documents, uint32_t index) {
    const auto &entity = scene_.objects()[index];
    const auto remember_inspector_scroll=[&](float y) {
      inspector_scroll_key_=entity.key;inspector_scroll_prefab_=entity.prefab;inspector_scroll_y_=y;inspector_scroll_pending_=true;
    };
    const auto defer_field_edit=[&](uint16_t component,uint8_t member,const std::string_view *value,bool reset=false) {
      if(deferred_field_edit_ && !(reset && deferred_field_edit_->object==index &&
          deferred_field_edit_->component==component && deferred_field_edit_->field==member)) return false;
      deferred_field_edit_=DeferredFieldEdit{index,component,member,value?std::string(*value):std::string{},reset,ImGui::GetScrollY()};
      return true;
    };
    const bool editable = writable_ && entity.source == 0;
    std::array<const sdk::SceneComponent *, sdk::max_components> inherited{}, authored{};
    const auto collect = [&](const sdk::SceneObject &object, auto &components) {
      for(auto i = object.first_component; i != sdk::scene_end; i = scene_.component(i).next) {
        const auto &component = scene_.component(i);
        components[component.type] = &component;
      }
    };
    if(const auto *base = prefab_for(entity)) {
      collect(*base, inherited);
      ImGui::TextDisabled("Prefab: %s", entity.base);
    }
    collect(entity, authored);
    const sdk::ComponentInfo *chosen = nullptr;
    if(editable && ImGui::BeginCombo("##add component", "Add Component")) {
      for(uint16_t id = 0; id < types_.size(); ++id) {
        const auto *type = scene_.type(id);
        if(!type) break;
        if(inherited[id] || authored[id] || std::string_view(type->name) == "Name") continue;
        if(ImGui::Selectable(type->name)) chosen = type;
      }
      ImGui::EndCombo();
    }
    if(editable && entity.prefab) {
      if(draw_add_component(root, documents, index, chosen)) {
        if(reveal_component_object_!=index) remember_inspector_scroll(ImGui::GetScrollY());
        return;
      }
    } else if(chosen) {
      const bool added=edit([&](auto &error) {return scene_.edit_component(index,chosen->id,true,error);});
      if(added) {reveal_component_object_=index;reveal_component_=chosen->id;}
      else remember_inspector_scroll(ImGui::GetScrollY());
      return;
    }
    for(uint16_t id = 0; id < types_.size(); ++id) {
      const auto *type = scene_.type(id);
      if(!type) break;
      if(!inherited[id] && !authored[id]) continue;
      const std::string_view type_name=type->name;
#ifndef __EMSCRIPTEN__
      const bool native_editor=three_d_context_&&
        (type_name=="Transform3D"||type_name=="MeshRenderer3D"||type_name=="Camera3D"||type_name=="Light3D"||type_name=="Motion3D"||type_name=="Sprite3D"||type_name=="Ui3D");
      if(native_editor) draw_three_d_inspector(root,index);
#endif
      ImGui::PushID(id);
      size_t local_count=0;
      if(authored[id]) for(auto f=authored[id]->first_field;f!=sdk::scene_end;f=scene_.field(f).next) ++local_count;
      bool pending=false;
#ifndef __EMSCRIPTEN__
      pending=component_pending(index,type->name);
#endif
      for(auto field=inline_fields_.lower_bound({index,id,0});field!=inline_fields_.end() && std::get<0>(field->first)==index && std::get<1>(field->first)==id;++field) pending|=field->second.pending();
      const bool reveal_component=reveal_component_object_==index && reveal_component_==id;
      const bool auto_expand=type_name=="Transform3D" || type_name=="Transform2D" ||
        type_name=="MeshRenderer3D" || type_name=="Sprite" || type_name=="Sprite3D" ||
        type_name=="Camera2D" || type_name=="Camera3D" || type_name=="Light3D";
      if(reveal_component) ImGui::SetNextItemOpen(true,ImGuiCond_Always);
      else if(component_disclosure_) ImGui::SetNextItemOpen(component_disclosure_>0,ImGuiCond_Always);
      else if(auto_expand) ImGui::SetNextItemOpen(true,ImGuiCond_Once);
      char header[160];
      if(local_count>0 && inherited[id])
        std::snprintf(header,sizeof(header),"%s (%zu %s, Prefab)",type->name,local_count,local_count==1?"override":"overrides");
      else if(inherited[id])
        std::snprintf(header,sizeof(header),"%s (Prefab)",type->name);
      else
        std::snprintf(header,sizeof(header),"%s",type->name);
      const bool expanded=ImGui::TreeNodeEx("component",ImGuiTreeNodeFlags_SpanAvailWidth|ImGuiTreeNodeFlags_FramePadding,"%s",header);
      if(pending) {
        const ImVec2 min=ImGui::GetItemRectMin(),max=ImGui::GetItemRectMax();
        const float radius=std::max(1.5f,ImGui::GetFontSize()*.16f);
        ImGui::GetWindowDrawList()->AddCircleFilled({max.x-ImGui::GetStyle().FramePadding.x-radius,(min.y+max.y)*.5f},radius,ImGui::GetColorU32(ImGuiCol_PlotHistogram),8);
      }
      ImGui::SetItemTooltip("%s · %zu local field overrides%s%s",type->name,local_count,inherited[id]?" · Prefab inheritance":"",pending?" · Unapplied / error":"");
      if(reveal_component) {ImGui::SetScrollHereY(.2f);reveal_component_object_=sdk::scene_end;reveal_component_=UINT16_MAX;}
      if(!expanded) {ImGui::PopID();continue;}
      if(editable && authored[id] && compact_button(inherited[id] ? "Remove local component overrides" : "Remove component")) {
        const float scroll_y=ImGui::GetScrollY();
        if(pending_drafts()) notice_="Apply or discard inspector edits before removing components.";
        else edit([&](auto &error) { return scene_.edit_component(index, id, false, error); });
        remember_inspector_scroll(scroll_y);
        ImGui::TreePop();ImGui::PopID();return;
      }
#ifndef __EMSCRIPTEN__
      if(native_editor) {
        const float scroll_y=ImGui::GetScrollY();
        const bool attempted=draw_three_d_inspector(root,index,id);
        ImGui::TreePop();ImGui::PopID();
        if(attempted) {remember_inspector_scroll(scroll_y);return;}
        continue;
      }
#endif
      std::array<const char *, sdk::max_component_fields> values{};
      const auto apply = [&](const sdk::SceneComponent *component) {
        if(!component) return;
        for(auto i = component->first_field; i != sdk::scene_end; i = scene_.field(i).next) {
          const auto &field = scene_.field(i);
          values[field.field] = field.value;
        }
      };
      apply(authored[id]);
      const auto local = values;
      values.fill(nullptr);
      apply(inherited[id]);
      const SpritePreview *sprite = nullptr;
      if(std::string_view(type->name) == "Sprite") {
        if(const auto *asset = typed_field(*type, "asset", sdk::FieldType::Path)) {
          const auto i = asset - type->fields;
          const auto *stem = local[i] ? local[i] : values[i];
          if(stem && *stem) sprite = &sprite_descriptor(root, stem, true);
        }
      }
      const auto *descriptor = sprite && !sprite->descriptor_error ? &sprite->descriptor : nullptr;
      const DoorFields door(*type);
      const auto effective_door_value = [&](const sdk::FieldInfo *field) -> const char * {
        if(!field) return nullptr;
        const auto i = field - type->fields;
        if(local[i] || values[i]) return local[i] ? local[i] : values[i];
        const auto *value = exported_default(registry_, type->name, field->name);
        return value ? value->c_str() : nullptr;
      };
      const auto *target = effective_door_value(door.scene);
      for(uint8_t position = 0; position < type->field_count; ++position) {
        const auto i = door.display_index(*type, position);
        const auto &field = type->fields[i];
        if(type_name=="Transform2D" && std::string_view(field.name)=="x") {
          const auto *y_field=sdk::find_field(*type,"y");
          if(y_field && y_field->type==sdk::FieldType::Float) {
            const auto y_index=static_cast<uint8_t>(y_field-type->fields);
            ImGui::TextUnformatted("Position XY");
            if(ImGui::BeginTable("##position_xy",2,ImGuiTableFlags_SizingStretchSame)) {
              const auto draw_axis=[&](uint8_t axis_index,const char *axis_name) {
                const auto &axis=type->fields[axis_index];
                char axis_default[sdk::max_value_text];
                const char *axis_value=local[axis_index]?local[axis_index]:values[axis_index];
                if(!axis_value) axis_value=field_default(registry_,*type,axis,axis_default);
                const char *axis_origin=local[axis_index]?"Local":values[axis_index]?"Prefab: ":axis_value?"Component default":"Default unavailable";
                ImGui::TableNextColumn();
                ImGui::TextDisabled("%s · %s%s",axis_name,axis_origin,!local[axis_index]&&values[axis_index]?entity.base:"");
                ImGui::PushID(axis_index);
                auto &draft=inline_fields_[{index,id,axis_index}];
                const char *text_value=axis_value?axis_value:"";
                if(draft.key!=entity.key || !draft.pending()) {draft.key=entity.key;draft.value=draft.original=text_value;draft.error.clear();}
                const auto &style=ImGui::GetStyle();
                const float action_width=ImGui::GetFrameHeight()+style.ItemSpacing.x;
                const float input_width=std::max(0.0f,ImGui::GetContentRegionAvail().x-action_width);
                std::string normalized;
                if(numeric_box("##field value",draft.value,draft.original,draft.error,axis.type,normalized,input_width,1.0f)) {
                  const std::string_view updated=normalized;
                  if(defer_field_edit(id,axis_index,&updated)) draft.value=draft.original=normalized;
                  else draft.error="Finish the current inspector edit first.";
                }
                bool reset=false;
                if(local[axis_index]) {
                  ImGui::SameLine();
                  reset=reset_icon_button("##reset_default");
                  char reset_buffer[sdk::max_value_text];
                  const auto *destination=values[axis_index]?values[axis_index]:field_default(registry_,*type,axis,reset_buffer);
                  ImGui::SetItemTooltip("Remove this local override. Destination: %s",destination?(*destination?destination:"\"\""):"Default unavailable");
                }
                if(reset) {
                  draft.error.clear();
                  if(defer_field_edit(id,axis_index,nullptr,true)) draft.value=draft.original;
                  else draft.error="Finish the current inspector edit first.";
                }
                if(!draft.error.empty()) ImGui::TextWrapped("%s",draft.error.c_str());
                ImGui::PopID();
              };
              draw_axis(i,"X");
              draw_axis(y_index,"Y");
              ImGui::EndTable();
            }
            continue;
          }
        }
        if(type_name=="Transform2D" && std::string_view(field.name)=="y") continue;
        const bool door_picker = door.has(field);
        char default_buffer[sdk::max_value_text];
        const auto *value = door_picker ? effective_door_value(&field) : local[i] ? local[i] : values[i];
        if(!value) value = field_default(registry_, *type, field, default_buffer);
        const bool category = is_collision_category(*type, field);
        const bool mask_field = is_collision_mask(*type, field);
        const char *text = value ? value : category ? "0" : mask_field ? "4294967295" : "";
        const auto &action_style=ImGui::GetStyle();
        const float reset_action_width=ImGui::GetFrameHeight();
        const float action_width=reset_action_width+action_style.ItemSpacing.x; // Keep value boxes fixed-width when an override creates the reset button.
        const auto picker=sprite_field(*type,field);
        const bool numeric_field=!field.choice_count && !mask_field && (field.type==sdk::FieldType::Float || field.type==sdk::FieldType::Int32 || field.type==sdk::FieldType::UInt32);
        const bool vfx_asset=(std::string_view(type->name)=="ParticleEmitter2D" || std::string_view(type->name)=="Vfx2D") && std::string_view(field.name)=="asset";
        const bool parent_field=type_name=="Parent3D" && std::string_view(field.name)=="parent";
        const bool entity_field=field.type==sdk::FieldType::Entity;
        const bool direct_text_field=editable && picker==SpriteField::Other && !door_picker && !category && !field.choice_count && !vfx_asset &&
          (field.type==sdk::FieldType::String || field.type==sdk::FieldType::Path);
        const bool inline_control=!door_picker && (picker!=SpriteField::Other || category || mask_field || field.choice_count || field.type==sdk::FieldType::Bool || numeric_field || direct_text_field || vfx_asset || entity_field);
        const float trailing_width=inline_control?action_width:0.0f;
        const char *origin=local[i]?"Local":values[i]?"Prefab: ":value?"Component default":"Default unavailable";
        if(editable) {
          ImGui::TextUnformatted(field.name);ImGui::SameLine();
          ImGui::TextDisabled("%s%s",origin,!local[i]&&values[i]?entity.base:"");
        } else {
          ImGui::TextWrapped("%s: %s",field.name,value?(*value?value:"\"\""):"Default unavailable");
          ImGui::TextDisabled("%s%s",origin,!local[i]&&values[i]?entity.base:"");
        }
        if(picker == SpriteField::Clip) describe_clip(text, descriptor);
        else if(picker == SpriteField::Asset && sprite && sprite->descriptor_error)
          ImGui::TextWrapped("%s", sprite->descriptor_error);
        ImGui::PushID(i);
        std::optional<std::string_view> selection;
        if(door_picker) selection = draw_door_field(root, documents, &field == door.scene, text,
                                                   target ? target : "", door.scene_capacity(), editable);
        else if(editable && picker!=SpriteField::Other) selection=pick_sprite(documents,picker,text,descriptor,trailing_width);
        if(editable && (std::string_view(type->name)=="ParticleEmitter2D" || std::string_view(type->name)=="Vfx2D") && std::string_view(field.name)=="asset") {
          if(const auto chosen=pick_string("No effect",text,[&](const auto &option) {for(const auto &effect:documents.effect_paths()) option(effect);},0,trailing_width)) selection=*chosen;
          ImGui::SetItemTooltip("Reusable .vfx.json composition: author emitters, sprites / clips and audio in VFX. Playing / emitting is game state, not embedded game simulation.");
        }
        std::string category_value;
        if(editable && category) {
          if(const auto choice = pick_collision_category(collision_categories_,text,trailing_width)) {
            category_value = std::to_string(*choice);
            selection = category_value;
          }
        }
        if(editable && mask_field) {
          if(const auto chosen = pick_collision_mask(collision_categories_, text)) {
            category_value = std::to_string(*chosen);
            selection = category_value;
          }
        }
        if(editable && field.choice_count) {
          ImGui::SetNextItemWidth(std::max(0.0f,ImGui::GetContentRegionAvail().x-trailing_width));
          if(const auto choice = pick_field_choice(field, text)) {
            category_value = std::to_string(*choice);
            selection = category_value;
          }
        } else if(editable && field.type == sdk::FieldType::Bool) {
          bool checked = false;
          sdk::parse_value(field.type, text, &checked);
          if(ImGui::Checkbox("##bool value", &checked)) selection = checked ? "true" : "false";
        }
        if(editable && !field.choice_count && (numeric_field || direct_text_field)) {
          auto &inline_field=inline_fields_[{index,id,i}];
          if(inline_field.key!=entity.key || !inline_field.pending()) {inline_field.key=entity.key;inline_field.value=inline_field.original=text;inline_field.error.clear();}
          const float input_width=std::max(0.0f,ImGui::GetContentRegionAvail().x-trailing_width);
          if(numeric_field) {
            std::string normalized;
            if(numeric_box("##field value",inline_field.value,inline_field.original,inline_field.error,field.type,normalized,input_width,field.type==sdk::FieldType::Float?0.1f:1.0f)) {
              const std::string_view updated=normalized;
              if(defer_field_edit(id,i,&updated)) inline_field.value=inline_field.original=normalized;
              else inline_field.error="Finish the current inspector edit first.";
            }
          } else {
            const bool enter=ImGui::InputText("##field value",&inline_field.value,ImGuiInputTextFlags_EnterReturnsTrue|ImGuiInputTextFlags_AutoSelectAll);
            if(ImGui::IsItemEdited()) inline_field.error.clear();
            const bool finished=enter||ImGui::IsItemDeactivatedAfterEdit();
            ImGui::SetItemTooltip("Edit directly; commits on Enter or when focus leaves the field.");
            const auto capacity=sdk::text_field_size(field.type);
            if(capacity && inline_field.value.size()>=static_cast<size_t>(capacity))
              ImGui::TextDisabled("Maximum %d UTF-8 bytes.",capacity-1);
            if(finished && inline_field.pending()) {
              remember_inspector_scroll(ImGui::GetScrollY());
              const std::string_view updated=inline_field.value;
              if(edit_scene_field(index,id,i,&updated)) inline_field.original=inline_field.value;
              else inline_field.error=notice_;
              ImGui::PopID();ImGui::TreePop();ImGui::PopID();return;
            }
          }
          if(!inline_field.error.empty()) ImGui::TextWrapped("%s",inline_field.error.c_str());
        }
        if(editable && entity_field) {
          if(auto chosen=pick_entity_reference(scene_,parent_field?"Parent entity":"##entity reference",text,parent_field?index:sdk::scene_end,trailing_width)) {
            category_value=std::move(*chosen);selection=category_value;
          }
        }
        if(!editable) { ImGui::PopID(); continue; }
        if(selection && (!local[i] || *selection != local[i])) {
          remember_inspector_scroll(ImGui::GetScrollY());
          edit_scene_field(index,id,i,&*selection);
          ImGui::PopID();
          ImGui::TreePop();ImGui::PopID();
          return;
        }
        if(local[i]) {
          if(inline_control) ImGui::SameLine();
          if(reset_icon_button("##reset_default")) {
            if(numeric_field) {
              if(!defer_field_edit(id,i,nullptr,true)) notice_="Finish the current inspector edit first.";
            } else {
              remember_inspector_scroll(ImGui::GetScrollY());
              edit_scene_field(index,id,i,nullptr);
              ImGui::PopID();ImGui::TreePop();ImGui::PopID();return;
            }
          }
          char reset_buffer[sdk::max_value_text];
          const auto *destination=values[i]?values[i]:field_default(registry_,*type,field,reset_buffer);
          ImGui::SetItemTooltip("Remove this local override. Destination: %s",destination?(*destination?destination:"\"\""):"Default unavailable");
        }
        if(entity_field) {
          const auto target=resolve_entity_reference(scene_,text);
          if(target.state==EntityReference::State::Missing)
            ImGui::TextWrapped("Target %s is not a placed entity in this scene. Choose another entity or None.",text);
          else if(target.state==EntityReference::State::Placed && compact_button(parent_field?"Select parent":"Select target"))
            selected_=target.object;
        }
        ImGui::PopID();
      }
      ImGui::TreePop();
      ImGui::PopID();
    }
  }

  void ScenePreview::prepare_scene(const Project &project) {
    if(!map_only_ && !loaded_) reload(project);
  }

  bool ScenePreview::ready(const Project &project) {
    if(map_only_) return true;
    prepare_scene(project);
    if(error_.empty()) return true;
    ImGui::TextWrapped("%s", error_.c_str());
    return false;
  }

  void ScenePreview::save_file(const Project &project, bool map) {
    finish_paint_stroke();
    if(!dirty(map)) return;
    if(!map) { save(project); return; }
    const auto path = project.root() / map_->path;
    try {
      if(scene_path(project.root(), map_->path.generic_u8string()) != path)
        throw std::runtime_error("Map path changed on disk; reload before saving.");
      const auto save_native = [&] {
        if(!map_->native.dirty()) return;
        if(!tiles().save(path, map_->save_error)) throw std::runtime_error(map_->save_error);
        map_->native.saved = map_->native.current;
      };
      if(map_->sidecar.dirty()) {
        const auto relative = map_->sidecar_path();
        const auto filename = project.root() / relative;
        const auto unchanged = [&] {
          std::string current;
          return map_->sidecar_original && scene_path(project.root(), relative.generic_u8string()) == filename &&
                 read_text(filename, current, map_sidecar_limit) && current == *map_->sidecar_original;
        };
        const std::string changed = "Map sidecar changed on disk; revert before saving solidity overrides.";
        if(!unchanged()) throw std::runtime_error(changed);
        auto json = nlohmann::json::parse(*map_->sidecar_original);
        tiles().write_solidity(json);
        auto output = json.dump(2) + '\n';
        if(output.size() > map_sidecar_limit) throw std::runtime_error("Map sidecar exceeds the supported size limit.");
        // The sidecar is checked against disk three times: before staging (fail fast), after staging (another program
        // may have written it while the copy was made), and after saving the native map (which can take long enough
        // for another write). Only then is it published, so the sidecar never pairs with a map it was not saved with.
        StagedFile staged(filename, output);
        if(!unchanged()) throw std::runtime_error(changed);
        if(map_->native.dirty()) save_native();
        else if(!tiles().unchanged(path)) throw std::runtime_error("Map changed on disk; revert before saving solidity overrides.");
        if(!unchanged()) throw std::runtime_error(changed);
        staged.publish();
        map_->sidecar_original = std::move(output);
        map_->sidecar.saved = map_->sidecar.current;
      } else save_native();
      map_->save_error.clear();
    } catch(const std::exception &error) { map_->save_error = error.what(); }
  }

  std::string ScenePreview::file_path(bool map) const { return map ? map_->path.generic_u8string() : path_; }
  const std::string &ScenePreview::save_problem(bool map) const {return map?map_->save_error:notice_;}

  void ScenePreview::revert_file(const Project &project, bool map) {
    if(map) discard_map(project);
    else reload(project);
  }

  ScenePreview::SpritePreview &ScenePreview::sprite_descriptor(const fs::path &root, std::string_view asset, bool inspect) {
    // The canvas uses cached data; visible inspector fields check each descriptor once per frame.
    const auto frame = ImGui::GetFrameCount();
    const auto found = sprite_previews_.find(asset);
    if(found != sprite_previews_.end() && (!inspect || found->second.checked_frame == frame)) return found->second;
    auto &preview = found == sprite_previews_.end() ? sprite_previews_[std::string(asset)] : found->second;
    preview.checked_frame = frame;
    fs::path path;
    try { path = scene_path(root, std::string(asset) + ".sprite.json"); }
    catch(const std::system_error &) {} // An authored byte string need not be a valid filesystem path.
    catch(const std::range_error &) {}
    std::error_code error;
    const auto modified = path.empty() ? fs::file_time_type::min() : fs::last_write_time(path, error);
    const auto size = path.empty() || error ? uintmax_t(-1) : fs::file_size(path, error);
    if(found != sprite_previews_.end() && preview.modified == modified && preview.descriptor_size == size) return preview;
    preview.modified = modified;
    preview.descriptor_size = size;
    preview.descriptor = {};
    maps_.retire_image(std::move(preview.image));
    preview.surface.reset();preview.pixels={};
    preview.image_attempted = false;
    std::string text;
    preview.descriptor_error = !read_text(path, text) ? "Sprite descriptor is missing or unreadable." :
      sdk::read_sprite_clips(nlohmann::json::parse(text, nullptr, false), preview.descriptor);
    return preview;
  }

  const ScenePreview::SpritePreview &ScenePreview::sprite_preview(const fs::path &root, std::string_view asset) {
    auto &preview = sprite_descriptor(root, asset, false);
    if(preview.image_attempted || preview.descriptor_error) return preview;
    preview.image_attempted = true;
    std::vector<uint8_t> bytes;
    if(read_file_limited(scene_path(root, preview.descriptor.image), 16 * 1024 * 1024, bytes) && !bytes.empty() && preview.pixels.decode(bytes).empty()) {
      preview.surface=std::make_unique<blit::Surface>(preview.pixels.pixels.get(),blit::PixelFormat::RGBA,blit::Size(preview.pixels.width,preview.pixels.height));
      preview.image.load_rgba(renderer_,preview.pixels.pixels.get(),preview.pixels.width,preview.pixels.height);
    }
    return preview;
  }

  const ScenePreview::EffectAsset &ScenePreview::effect_asset(const fs::path &root, std::string_view path) {
    const auto now = ImGui::GetTime();
    const auto found = effect_assets_.find(path);
    const bool first = found == effect_assets_.end();
    auto &asset = first ? effect_assets_[std::string(path)] : found->second;
    if(!first && now < asset.next_check) return asset;
    asset.next_check = now + 1.0;
    const auto stamp = [&](std::string_view name) {
      DoorSourceStamp source;
      try { source.file = scene_path(root, name); }
      catch(const std::system_error &) {} // An authored byte string need not be a valid filesystem path.
      catch(const std::range_error &) {}
      if(!source.file.empty()) {
        std::error_code error;
        source.modified = fs::last_write_time(source.file, error);
        if(!error) source.size = fs::file_size(source.file, error);
      }
      return source;
    };
    // Every file the last load read, including one that failed, so repairing it reloads too.
    if(!first && std::all_of(asset.sources.begin(), asset.sources.end(), [&](const auto &source) {
      return stamp(source.first) == source.second;
    })) return asset;
    ++asset.generation;
    asset.error.clear();
    asset.layer_art.clear();
    asset.clips.clear();
    asset.arts.clear();
    asset.sources.clear();
    const auto read = [&](const std::string &name, auto &bytes, size_t limit) {
      asset.sources.emplace_back(name, stamp(name));
      const auto &file = asset.sources.back().second.file;
      if(file.empty() || !read_file_limited(file, limit, bytes)) throw std::runtime_error("Missing or unreadable " + name + ".");
    };
    try {
      std::string text;
      read(std::string(path), text, sdk::detail::vfx_text_limit);
      asset.effect = sdk::detail::read_vfx_descriptor(nlohmann::json::parse(text));
      for(const auto &layer : asset.effect.layers) {
        if(layer.disc_count) {
          asset.layer_art.push_back(nullptr);
          asset.clips.push_back(nullptr);
          continue;
        }
        const auto [entry, inserted] = asset.arts.try_emplace(layer.sprite);
        auto &art = entry->second;
        if(inserted) {
          const auto descriptor = layer.sprite + ".sprite.json";
          std::string sprite_text;
          read(descriptor, sprite_text, scene_file_limit);
          if(const char *error = sdk::read_sprite_clips(nlohmann::json::parse(sprite_text), art.clips)) throw std::runtime_error(descriptor + ": " + error);
          std::vector<uint8_t> bytes;
          read(art.clips.image, bytes, 16 * 1024 * 1024);
          if(const auto error = art.pixels.decode(bytes); !error.empty()) throw std::runtime_error(art.clips.image + ": " + error);
          art.surface = std::make_unique<blit::Surface>(art.pixels.pixels.get(), blit::PixelFormat::RGBA, blit::Size(art.pixels.width, art.pixels.height));
          art.grid = sdk::detail::make_vfx_grid(art.clips, unsigned(art.pixels.width), unsigned(art.pixels.height));
        }
        asset.layer_art.push_back(&art);
        asset.clips.push_back(sdk::detail::vfx_clip(layer, art.clips, art.grid, art.animations));
      }
    } catch(const std::exception &failure) {
      asset.error = std::string(path) + ": " + failure.what();
      asset.layer_art.clear();
      asset.clips.clear();
      asset.arts.clear();
    }
    return asset;
  }

  const ScenePreview::DoorDestination &ScenePreview::door_destination(const fs::path &root, std::string_view path, bool refresh) {
    const auto now = ImGui::GetTime();
    const auto found = door_destinations_.find(path);
    const bool first = found == door_destinations_.end();
    auto &destination = first ? door_destinations_[std::string(path)] : found->second;
    if(!first && !refresh && now < destination.next_check) return destination;
    destination.next_check = now + 1.0;

    const auto stamp = [&](std::string_view name) {
      DoorSourceStamp source;
      try { source.file = scene_path(root, name); }
      catch(const std::system_error &) {}
      catch(const std::range_error &) {}
      if(!source.file.empty()) {
        std::error_code error;
        source.modified = fs::last_write_time(source.file, error);
        if(!error) source.size = fs::file_size(source.file, error);
      }
      return source;
    };
    // Include attempted reads so repairing a missing include invalidates the cached error, too.
    if(!first && std::all_of(destination.sources.begin(), destination.sources.end(), [&](const auto &source) {
      return stamp(source.first) == source.second;
    })) return destination;
    destination.sources.clear();
    destination.arrivals.clear();
    destination.error.clear();
    constexpr std::string_view suffix = ".scene";
    if(path.size() <= suffix.size() || path.substr(path.size() - suffix.size()) != suffix) {
      destination.error = "Expected a project-relative .scene path.";
      return destination;
    }

    struct DestinationReader {
      decltype(stamp) &stamp_file;
      DoorDestination &destination;
      std::deque<std::string> contents;
    } files{stamp, destination, {}};
    const auto read = [](void *context, std::string_view name, std::string_view &text) {
      auto &files = *static_cast<DestinationReader *>(context);
      const auto &source = files.destination.sources.emplace_back(std::string(name), files.stamp_file(name));
      auto &buffer = files.contents.emplace_back();
      if(!read_text(source.second.file, buffer)) return false;
      text = buffer;
      return true;
    };
    sdk::SceneDocument target(scene_authoring_limits(types_.data(), type_count_));
    sdk::SceneError error;
    const auto count = static_cast<uint16_t>(registry_.at("components").size());
    if(!sdk::read_scene_authoring(target, path, {&files, read}, error, types_.data(), count)) {
      destination.error = scene_diagnostic(error);
      return destination;
    }

    uint16_t transform = 0;
    while(const auto *type = target.type(transform)) {
      if(std::string_view(type->name) == "Transform2D") break;
      ++transform;
    }
    const auto has_transform = [&](const sdk::SceneObject &object) {
      for(auto i = object.first_component; i != sdk::scene_end; i = target.component(i).next)
        if(target.component(i).type == transform) return true;
      return false;
    };
    std::vector<std::string_view> transformed_prefabs;
    for(const auto &object : target.objects())
      if(object.prefab && has_transform(object)) transformed_prefabs.emplace_back(object.key);
    std::sort(transformed_prefabs.begin(), transformed_prefabs.end());
    std::map<std::string_view, bool> named;
    for(const auto &object : target.objects()) {
      if(object.prefab || !*object.name) continue;
      const bool positioned = has_transform(object) ||
        std::binary_search(transformed_prefabs.begin(), transformed_prefabs.end(), std::string_view(object.base));
      if(!named.emplace(object.name, positioned).second) {
        destination.error = std::string(target.sources()[object.source].path) + ':' + std::to_string(object.line) +
                            ": duplicate entity name: " + object.name;
        return destination;
      }
    }
    for(const auto &[name, positioned] : named)
      if(positioned) destination.arrivals.emplace_back(name);
    return destination;
  }

  std::optional<std::string_view> ScenePreview::draw_door_field(const fs::path &root, Documents &documents,
                                                               bool scene_field, const char *value, const char *scene,
                                                               int scene_capacity, bool editable) {
    const auto *destination = *scene && std::string_view(scene).size() < static_cast<size_t>(scene_capacity) &&
      sdk::valid_project_relative_path(scene)
      ? &door_destination(root, scene) : nullptr;
    const bool valid_scene = destination && destination->error.empty();
    const auto capacity = scene_field ? scene_capacity : sdk::string_field_size;
    if(std::string_view(value).size() >= static_cast<size_t>(capacity))
      ImGui::TextWrapped("Door.%s can hold at most %d UTF-8 bytes.", scene_field ? "scene" : "arrival", capacity - 1);
    else if(scene_field && *value && !sdk::valid_project_relative_path(value))
      ImGui::TextWrapped("Door.scene must be a project-relative path using /.");
    else if(scene_field && destination && !valid_scene)
      ImGui::TextWrapped("Destination scene: %s", destination->error.c_str());
    else if(!scene_field && *value) {
      if(!valid_scene) ImGui::TextWrapped("Cannot resolve this arrival without a valid destination scene.");
      else if(!std::binary_search(destination->arrivals.begin(), destination->arrivals.end(), value))
        ImGui::TextWrapped("No entity with this name and Transform2D in the saved destination scene.");
    }
    if(!editable) return std::nullopt;
    const char *blank = scene_field ? "No destination scene (blank)" : "No arrival name (blank)";
    return pick_string(blank, value, [&](const auto &option) {
      if(scene_field) {
        if(ImGui::IsWindowAppearing()) documents.refresh_files();
        for(const auto &path : documents.scene_paths()) option(path);
        if(documents.scene_paths().empty()) ImGui::TextDisabled("No .scene files found.");
      } else {
        if(destination && ImGui::IsWindowAppearing()) door_destination(root, scene, true);
        if(!destination || !destination->error.empty()) {
          ImGui::TextDisabled("Choose a valid destination scene to list arrivals.");
        } else {
          for(const auto &name : destination->arrivals) option(name);
          if(destination->arrivals.empty()) ImGui::TextDisabled("No named entities with Transform2D in the saved scene.");
        }
      }
    }, capacity);
  }

  bool ScenePreview::show_solid_overlay() const {
    return (paint_mode() && map_->solid_brush) || shown_tile_property_ == "solid";
  }

  const sdk::TilesetDescriptor::Assignments *ScenePreview::shown_tile_property() const {
    const std::string_view name = show_solid_overlay() ? "solid" : std::string_view(shown_tile_property_);
    if(name.empty()) return nullptr;
    const auto found = map_->tile_properties.find(name);
    return found == map_->tile_properties.end() ? nullptr : &found->second;
  }

  bool ScenePreview::can_validate_route() const {
    const auto *map=tiles().map();
    return !map_only_ && map && !map->infinite && uint64_t(map->bounds.w)*map->bounds.h<=blit::MapCodecLimits::max_cells && map_->tile_properties.find("path")!=map_->tile_properties.end();
  }

  void ScenePreview::refresh_route() {
    const std::array<uint64_t, 3> revisions{revision_, map_->revision, map_->load_revision};
    if(route_revision_ == revisions) return;
    route_revision_ = revisions;
    route_cells_.clear();
    if(markers_dirty_) refresh_markers();

    const auto &map = *tiles().map();
    const auto &objects = scene_.objects();
    const auto endpoint = [&](std::string_view name, blit::Point &cell) -> const char * {
      const bool spawn = name == "spawn";
      const auto marker = std::find_if(markers_.begin(), markers_.end(), [&](const auto &marker) {
        return objects[marker.object].name == name;
      });
      if(marker == markers_.end())
        return spawn ? "No entity named 'spawn' with Transform2D." : "No entity named 'goal' with Transform2D.";
      if(sdk::centered_route_cell(map.bounds.w,map.bounds.h,map.cell_size(),marker->x-double(map.bounds.x)*map.projection.cell_width,marker->y-double(map.bounds.y)*map.projection.cell_height,cell))
        return nullptr;
      if(cell.x < 0)
        return spawn ? "'spawn' is outside the map." : "'goal' is outside the map.";
      return spawn ? "Center 'spawn' on its tile." : "Center 'goal' on its tile.";
    };
    blit::Point spawn{-1, -1}, goal{-1, -1};
    if(const auto *error = endpoint("spawn", spawn)) {
      route_issue_ = {error, spawn};
      return;
    }
    if(const auto *error = endpoint("goal", goal)) {
      route_issue_ = {error, goal};
      return;
    }
    const auto &property = map_->tile_properties.find("path")->second;
    route_issue_ = sdk::trace_route(map.bounds.w, map.bounds.h, spawn, goal, [&](blit::Point cell) {
      for(const auto &entry : map.layers) {
        const auto id=entry.second.tile_at({cell.x+map.bounds.x,cell.y+map.bounds.y});
        if(id && property.test(id)) return true;
      }
      return false;
    }, [&](blit::Point cell) {route_cells_.push_back({cell.x+map.bounds.x,cell.y+map.bounds.y});});
    if(route_issue_.message) route_cells_.clear();
    if(route_issue_.cell.x>=0 && route_issue_.cell.y>=0) {route_issue_.cell.x+=map.bounds.x;route_issue_.cell.y+=map.bounds.y;}
  }

  void ScenePreview::draw_viewport(const Project &project, ImGuiKey frame_key, ImGuiKey pan_key) {
    for(auto &[path, document] : maps_.documents_)
      if(document->stroke_owner && document->stroke_owner != this) document->finish_stroke();
    const auto reload_view = [&] {
      if(map_only_ || !dirty(true)) discard_map(project);
      if(!map_only_) reload(project);
    };
    ImGui::BeginDisabled(dirty(map_only_));
    if(compact_button("Reload")) reload_view();
    ImGui::EndDisabled();
    if(dirty(map_only_)) ImGui::SetItemTooltip("Save or use File > Revert before reloading.");
    if(!ready(project)) return;
    if(three_d()) {
#ifndef __EMSCRIPTEN__
      if(three_d_context_) draw_three_d(project, frame_key, pan_key);
      else ImGui::TextWrapped("Native 3D rendering requires the editor's shared 3D preview context.");
#else
      frame_requested_ = false;
      ImGui::TextWrapped("3D scenes need the desktop editor for rendering and authoring. 2D scenes and maps remain editable in the browser.");
#endif
      return;
    }
    prepare_map(project);
    toolbar_next("Frame");
    const bool frame = !map_only_ && (compact_button("Frame") || std::exchange(frame_requested_, false));
    if(!map_only_) {
      ImGui::SetItemTooltip("Frame Selection (%s)", ImGui::GetKeyName(frame_key));
      toolbar_next("Fit Screen");
    }
    const bool fit = compact_button(map_only_ ? "Fit Map" : "Fit Screen");
    toolbar_next("View options...");
    if(compact_button("View options...")) {
      ImGui::OpenPopup("Viewport options");
    }
    const auto work=ImGui::GetMainViewport()->WorkSize;
    ImGui::SetNextWindowSizeConstraints({std::min(work.x*.9f,ImGui::GetFontSize()*16),0},{std::min(work.x*.9f,ImGui::GetFontSize()*36),work.y*.8f});
    if(ImGui::BeginPopup("Viewport options")) {
      ImGui::Checkbox("Grid", &show_grid_);
      if(!map_only_) {
        const bool route_available = can_validate_route();
        ImGui::BeginDisabled(!route_available && !show_route_);
        ImGui::Checkbox("Validate Route", &show_route_);
        ImGui::EndDisabled();
        if(ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
          ImGui::SetTooltip("Trace from 'spawn' to 'goal' using the saved 'path' tile property on all layers.\nUses the current scene and tile edits without saving.");
        ImGui::Checkbox("Snap", &snap_);
        ImGui::Checkbox("Play effects", &play_effects_);
        ImGui::SetItemTooltip("Play the scene's particle emitters and VFX in the viewport, looping finite effects. View only.");
        ImGui::TextUnformatted("Grid px");ImGui::SameLine();
        numeric_edit<int>("##Grid px",sdk::FieldType::Int32,grid_size_,grid_size_,ImGui::GetFontSize()*5,1.0f,1,512);
        ImGui::SetItemTooltip("Entity grid and snapping in world pixels. In Paint mode the grid follows the tileset.");
        ImGui::TextUnformatted("Guide size (pixels)");
        numeric_pair<int>("##Guide width","##Guide height",sdk::FieldType::Int32,screen_size_,1.0f,96,4096);
        ImGui::TextWrapped("View only · not saved to game. Game rendering settings are separate in File -> Project Rendering.");
      }
      ImGui::SeparatorText("Native tiles / image collections");
      if(tiles().map()) {
        if(ImGui::BeginCombo("Tileset",map_->tileset.empty()?"All native art":map_->tileset.c_str())) {
          for(const auto &binding:tiles().map()->tilesets) if(ImGui::Selectable(binding.source.c_str(),binding.source==map_->tileset)) {map_->preferred_tileset=binding.source;map_->loaded=false;}
          ImGui::EndCombo();
        }
        uint64_t count=UINT32_MAX;const auto first=tileset_first_ref();
        for(const auto &binding:tiles().map()->tilesets) if(binding.source==map_->tileset) count=binding.tile_count;
        if(const auto selected=tiles().draw_palette(first,count)) select_brush(*selected);
        if(compact_button("Eraser")) select_brush(0);
      }
      ImGui::SeparatorText("Show Tile Property");
      if(tiles().map()) {
        static const std::string solid_property = "solid";
        const auto *shown = shown_tile_property_ == "solid" || map_->tile_properties.count(shown_tile_property_)
          ? shown_tile_property_.c_str() : "";
        if(const auto selection = pick_string("Off", shown, [&](const auto &option) {
          option(solid_property);
          for(const auto &entry : map_->tile_properties)
            if(entry.first != "solid") option(entry.first);
        })) shown_tile_property_.assign(*selection);
        ImGui::TextDisabled("Checks all layers, including hidden ones.");
      } else ImGui::TextDisabled("No tile properties on this map.");
      ImGui::EndPopup();
    }
    const char *paint_hint = nullptr;
    if(tiles().map()) {
      toolbar_next("Paint: off");
      if(compact_button(map_->paint ? "Paint: on###paint" : "Paint: off###paint")) {
        finish_paint_stroke();
        map_->paint = !map_->paint;
        map_->paint_initialized = true;
        dragging_ = sdk::scene_end;
      }
      if(!map_->paint) {
        ImGui::SetItemTooltip("%s", map_only_ ? "Turn on to paint tiles instead of panning." :
                                               "Turn on to paint tiles instead of moving entities.");
      } else {
        if(!map_->solid_brush && !paint_problem()) {
          const auto &layer = tiles().map()->layer_order[map_->layer];
          if(map_->terrain_brush) ImGui::SetItemTooltip("Terrain %s -> %s", map_->terrain_brush->name.c_str(), layer.c_str());
          else if(map_->brush == 0) ImGui::SetItemTooltip("Eraser -> %s", layer.c_str());
          else ImGui::SetItemTooltip("Tile %llu -> %s",static_cast<unsigned long long>(map_->brush),layer.c_str());
        }
        using Override = sdk::SolidOverride;
        const std::pair<const char *, std::optional<Override>> brushes[] = {
          {"Tiles", std::nullopt}, {"Solid", Override::Solid}, {"Walkable", Override::Walkable},
          {"Inherit", Override::Inherit}
        };
        const char *label = map_->terrain_brush ? "Terrain" : "Tiles";
        for(const auto &[name, mode] : brushes) if(mode == map_->solid_brush && !map_->terrain_brush) label = name;
        toolbar_next("Tiles",ImGui::GetFontSize()*7);
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 7);
        if(ImGui::BeginCombo("##map brush", label)) {
          for(const auto &[name, mode] : brushes)
            if(ImGui::Selectable(name, mode == map_->solid_brush && !map_->terrain_brush)) {
              finish_paint_stroke();
              map_->solid_brush = mode;
              map_->terrain_brush.reset();
              map_->terrain_error.clear();
            }
          for(const auto &set : map_->terrains) {
            ImGui::PushID(&set);
            if(ImGui::BeginMenu(set.name.c_str())) {
              if(color_chip_selectable("No terrain (transition eraser)", 0)) select_terrain_brush(set, 0);
              for(size_t color = 0; color < set.colors.size(); ++color) {
                ImGui::PushID(int(color));
                if(color_chip_selectable(set.colors[color].name.c_str(), rgb_color(terrain_rgb(set.colors[color].color, 0x3c3c3c))))
                  select_terrain_brush(set, static_cast<uint8_t>(color + 1));
                ImGui::PopID();
              }
              ImGui::EndMenu();
            }
            ImGui::PopID();
          }
          ImGui::EndCombo();
        }
        ImGui::SetItemTooltip("Choose tile/solidity mode or a saved terrain set and color. Author terrain tags in Tilesets.");
        if(map_->terrain_brush) {
          const auto &set = *map_->terrain_brush;
          toolbar_next(set.name.c_str());
          ImGui::TextDisabled("%s / %s", set.name.c_str(), map_->terrain_color ? set.colors[map_->terrain_color - 1].name.c_str() : "No terrain");
        }
        draw_tool_bar();
        paint_hint = paint_problem();
      }
    }
    toolbar_next("Scene unsaved");
    const bool map_status = map_only_ || paint_mode();
    const size_t unapplied=map_status?0:pending_drafts();
    if(unapplied) ImGui::TextColored(ImVec4(0.95f,0.75f,0.30f,1.0f),"Scene · %zu unapplied · Save blocked",unapplied);
    else ImGui::TextDisabled("%s", map_status ? (tiles().map() ? (dirty(true) ? "Map unsaved" : "Map saved") : "Map unavailable") :
                                          (dirty(false) ? "Scene unsaved" : "Scene saved"));
    if(paint_mode()) {
      if(map_->solid_brush) ImGui::TextDisabled("Paint target: logical solidity (no tile layer required)");
      else if(map_->layer<tiles().map()->layer_order.size()) ImGui::TextWrapped("Paint target: %s",tiles().map()->layer_order[map_->layer].c_str());
    }
    if(paint_hint) ImGui::TextWrapped("%s", paint_hint);
    if(!map_->terrain_error.empty()) ImGui::TextWrapped("%s", map_->terrain_error.c_str());
    if(!map_->metadata_error.empty()) ImGui::TextWrapped("%s", map_->metadata_error.c_str());
    const ImVec2 canvas_min = ImGui::GetCursorScreenPos(), canvas_available = ImGui::GetContentRegionAvail();
    draw_canvas(project.root(), frame, fit, frame_key, pan_key);
    viewport_notices(canvas_min, {canvas_min.x + canvas_available.x, canvas_min.y + canvas_available.y},
                     {{map_->save_error, true}, {notice_, true}, {saved_notice(), false}});
  }

  void ScenePreview::draw_objects(const Project &project,bool prefabs,Documents &documents) {
    if(map_only_) {ImGui::TextDisabled("Entities and prefabs belong to scene tabs.");return;}
    if(!ready(project)) return;
    // The Collision Categories dialog saves names without reloading scenes.
    if(collision_categories_ != project.collision_categories()) collision_categories_ = project.collision_categories();
    const char *filename=path_.c_str()+(path_.find_last_of('/')+1);
    ImGui::TextUnformatted(filename);ImGui::SetItemTooltip("Scene: %s",path_.c_str());
    const char *status=dirty(false)?"Authoring · Unsaved":"Authoring · Saved";
    toolbar_next(status);ImGui::TextDisabled("%s",status);
    if(compact_button("Scene actions...")) ImGui::OpenPopup("Scene inspector actions");
    bool applied=false;
    if(ImGui::BeginPopup("Scene inspector actions")) {
      ImGui::TextWrapped("Scene: %s",path_.c_str());
      if(ImGui::MenuItem("Reveal viewport")) reveal_requested_=true;
      if(ImGui::MenuItem("Expand components")) component_disclosure_=1;
      if(ImGui::MenuItem("Collapse components")) component_disclosure_=-1;
      if(pending_drafts()) {
        ImGui::Separator();
        if(ImGui::MenuItem("Apply all inspector edits")) {apply_drafts();applied=true;}
        if(ImGui::MenuItem("Discard all inspector edits")) discard_drafts();
      }
      ImGui::EndPopup();
    }
    if(applied) return;
    if(writable_) {
      toolbar_next(prefabs?"Add prefab...":"Add entity...");
      draw_add_object(prefabs);
    }
    auto &filter=prefabs?prefab_filter_:entity_filter_;auto &selection=prefabs?selected_prefab_:selected_;
    const sdk::ComponentInfo *parent_type=nullptr;
    uint8_t parent_field=UINT8_MAX;
    if(!prefabs && three_d()) for(uint16_t type=0;type<type_count_;++type) {
      const auto *info=scene_.type(type);
      if(!info || std::string_view(info->name)!="Parent3D") continue;
      for(uint8_t field=0;field<info->field_count;++field) if(std::string_view(info->fields[field].name)=="parent") {
        parent_type=info;parent_field=field;break;
      }
      break;
    }

    const auto parent_key_for=[&](uint32_t object)->std::string_view {
      if(!parent_type || object>=scene_.objects().size()) return {};
      const auto &entry=scene_.objects()[object];
      for(uint32_t c=entry.first_component;c!=sdk::scene_end;c=scene_.component(c).next) if(scene_.component(c).type==parent_type->id)
        for(uint32_t f=scene_.component(c).first_field;f!=sdk::scene_end;f=scene_.field(f).next) if(scene_.field(f).field==parent_field) {
          std::string_view reference=scene_.field(f).value;
          if(reference.empty() || reference=="null") return {};
          if(reference.front()=='@') reference.remove_prefix(1);
          return reference;
        }
      return {};
    };
    // Entities and Prefabs share one list layout: sort toggle, then filter. Each list keeps its own sort.
    bool &sort_by_name=prefabs?sort_prefabs_by_name_:sort_entities_by_name_;
    {
      const float sort_width=std::max(ImGui::CalcTextSize("Sort: Scene order").x,ImGui::CalcTextSize("Sort: Name").x)+ImGui::GetStyle().FramePadding.x*2.0f;
      if(compact_button(sort_by_name?"Sort: Name":"Sort: Scene order",sort_width)) sort_by_name=!sort_by_name;
      toolbar_next("Filter");
    }

    const auto by_entity_name=[&](uint32_t a,uint32_t b) {
      const auto &left=scene_.objects()[a],&right=scene_.objects()[b];
      const std::string_view l=*left.name?left.name:left.key,r=*right.name?right.name:right.key;
      return l==r?std::string_view(left.key)<std::string_view(right.key):l<r;
    };
    auto &hierarchy=entity_hierarchy_;
    const size_t object_count=scene_.objects().size();
    if(parent_type && (hierarchy.revision!=revision_ || hierarchy.epoch!=three_d_epoch_ || hierarchy.component!=parent_type->id ||
                       hierarchy.field!=parent_field || hierarchy.sorted!=sort_entities_by_name_ || hierarchy.parent.size()!=object_count)) {
      hierarchy.order.clear();hierarchy.order.reserve(object_count);
      hierarchy.parent.assign(object_count,sdk::scene_end);
      hierarchy.first_child.assign(object_count,sdk::scene_end);
      hierarchy.next_sibling.assign(object_count,sdk::scene_end);
      std::vector<std::pair<std::string_view,uint32_t>> keys;keys.reserve(object_count);
      for(uint32_t i=0;i<object_count;++i) if(!scene_.objects()[i].prefab) {
        hierarchy.order.push_back(i);keys.emplace_back(scene_.objects()[i].key,i);
      }
      if(sort_entities_by_name_) std::stable_sort(hierarchy.order.begin(),hierarchy.order.end(),by_entity_name);
      std::stable_sort(keys.begin(),keys.end(),[](const auto &a,const auto &b) {return a.first<b.first;});
      const auto resolve_parent=[&](std::string_view key) {
        const auto found=std::lower_bound(keys.begin(),keys.end(),key,[](const auto &entry,std::string_view value) {return entry.first<value;});
        return found!=keys.end() && found->first==key?found->second:sdk::scene_end;
      };
      for(uint32_t i:hierarchy.order) if(const auto key=parent_key_for(i);!key.empty()) hierarchy.parent[i]=resolve_parent(key);
      std::vector<uint32_t> last_child(object_count,sdk::scene_end);
      for(uint32_t i:hierarchy.order) {
        const uint32_t parent=hierarchy.parent[i];if(parent==sdk::scene_end || parent==i) continue;
        if(hierarchy.first_child[parent]==sdk::scene_end) hierarchy.first_child[parent]=i;
        else hierarchy.next_sibling[last_child[parent]]=i;
        last_child[parent]=i;
      }
      hierarchy.revision=revision_;hierarchy.epoch=three_d_epoch_;hierarchy.component=parent_type->id;
      hierarchy.field=parent_field;hierarchy.sorted=sort_entities_by_name_;
    }
    if(parent_type) {
      hierarchy.visible.resize(object_count);std::fill(hierarchy.visible.begin(),hierarchy.visible.end(),0);
      hierarchy.visited.resize(object_count);std::fill(hierarchy.visited.begin(),hierarchy.visited.end(),0);
    }
    filter_input("##filter",filter);
    ImGui::SetItemTooltip("%s",prefabs?"Filter prefab name or key":"Filter name, key, or folder");
    const bool reveal=selection!=listed_selection_[prefabs?1:0];
    const auto delete_entity=[&](uint32_t target) {
      if(pending_drafts()) notice_="Apply or discard inspector edits before deleting entities.";
      else if(edit([&](auto &error) {return scene_.delete_entity(target,error);})) {
        if(selected_==target) selected_=sdk::scene_end;
        else if(selected_!=sdk::scene_end && selected_>target) --selected_;
      }
    };
    uint32_t context_delete=sdk::scene_end,move_from=sdk::scene_end,move_to=sdk::scene_end;
    uint32_t reparent_child=sdk::scene_end,reparent_target=sdk::scene_end,folder_dialog=sdk::scene_end;
    // An entity dropped on a folder row, applied after the list like the other list edits.
    uint32_t folder_child=sdk::scene_end;std::string folder_target;
    const auto set_folder=[&](uint32_t target,const std::string &path)->bool {
      if(pending_drafts()) {notice_="Apply or discard inspector edits before moving entities to a folder.";return false;}
      return edit([&](auto &error) {return scene_.set_entity_group(target,path,error);});
    };

    const auto drop_entity=[&](uint32_t target,ImVec2 row_min,ImVec2 row_max,bool allow_reorder,bool allow_parent) {
      if(!ImGui::BeginDragDropTarget()) return;
      const auto flags=ImGuiDragDropFlags_AcceptBeforeDelivery|ImGuiDragDropFlags_AcceptNoDrawDefaultRect;
      if(const auto *payload=ImGui::AcceptDragDropPayload("SCENE_OBJECT_INDEX",flags)) {
        if(payload->DataSize==sizeof(uint32_t)) {
          const uint32_t source=*static_cast<const uint32_t *>(payload->Data);
          if(source<scene_.objects().size() && source!=target && scene_.objects()[source].source==0) {
            const float middle=(row_min.y+row_max.y)*.5f;
            const float edge=std::min((row_max.y-row_min.y)*.25f,std::max(3.0f,ImGui::GetFrameHeight()*.22f));
            const float mouse_y=ImGui::GetIO().MousePos.y;
            const bool after=mouse_y>=middle;
            const bool source_can_reorder=allow_reorder && !scene_.objects()[source].prefab;
            const bool insertion_edge=!allow_parent || (source_can_reorder && (mouse_y<=row_min.y+edge || mouse_y>=row_max.y-edge));
            auto &draw=*ImGui::GetWindowDrawList();
            if(insertion_edge && source_can_reorder) {
              if(payload->Preview) {
                const float y=after?row_max.y:row_min.y;
                draw.AddLine({row_min.x+1,y},{row_max.x-1,y},ImGui::GetColorU32(ImGuiCol_DragDropTarget),2.0f);
              }
              if(payload->Delivery) {move_from=source;move_to=target+(after?1u:0u);}
            } else if(allow_parent) {
              if(payload->Preview) draw.AddRect(row_min,row_max,ImGui::GetColorU32(ImGuiCol_DragDropTarget),ImGui::GetStyle().FrameRounding,0,2.0f);
              if(payload->Delivery) {reparent_child=source;reparent_target=target;}
            }
          }
        }
      }
      ImGui::EndDragDropTarget();
    };
    const auto draw_list=[&] {
    std::vector<uint32_t> rows;
    for(uint32_t i=0;i<scene_.objects().size();++i) {
      const auto &entity=scene_.objects()[i];
      if(entity.prefab!=prefabs) continue;
      const std::string_view name=*entity.name?entity.name:entity.key;
      const std::string_view group=scene_.entity_group(i);
      const auto parent=filter.empty()?std::string_view{}:parent_key_for(i);
      if(!filter.empty() && name.find(filter)==name.npos && std::string_view(entity.key).find(filter)==std::string_view(entity.key).npos && group.find(filter)==group.npos && parent.find(filter)==parent.npos) continue;
      rows.push_back(i);
    }
    if(sort_by_name) std::stable_sort(rows.begin(),rows.end(),by_entity_name);

    if(parent_type) for(uint32_t row:rows) hierarchy.visible[row]=1;
    const auto move_neighbor=[&](uint32_t index,int direction) {
      if(direction<0) {for(uint32_t i=index;i>0;--i) if(!scene_.objects()[i-1].prefab && scene_.objects()[i-1].source==0) return i-1;}
      else for(uint32_t i=index+1;i<scene_.objects().size();++i) if(!scene_.objects()[i].prefab && scene_.objects()[i].source==0) return i;
      return sdk::scene_end;
    };

    const auto has_visible_children=[&](uint32_t object) {
      for(uint32_t child=hierarchy.first_child[object];child!=sdk::scene_end;child=hierarchy.next_sibling[child])
        if(hierarchy.visible[child]) return true;
      return false;
    };
    const auto draw_entity_row=[&](uint32_t i,bool expandable)->bool {
      const auto &entity=scene_.objects()[i];
      const std::string_view name=*entity.name?entity.name:entity.key;
      std::string label(name);
      if(entity.source) label+=" [read-only]";
      if(*entity.base) label+=" [prefab]";
      const auto parent=parent_key_for(i);
      const bool nested_parent=parent_type && hierarchy.parent[i]!=sdk::scene_end && hierarchy.visible[hierarchy.parent[i]];
      if(!parent.empty() && !nested_parent) {label+=" -> ";label.append(parent.data(),parent.size());}
      bool expanded=false;
      ImVec2 row_min{},row_max{};
      if(expandable) {
        ImGuiTreeNodeFlags flags=ImGuiTreeNodeFlags_SpanAvailWidth|ImGuiTreeNodeFlags_OpenOnArrow|ImGuiTreeNodeFlags_FramePadding;
        if(selection==i) flags|=ImGuiTreeNodeFlags_Selected;
        if(i==expand_parent_once_) ImGui::SetNextItemOpen(true,ImGuiCond_Always);
        expanded=disclosure_tree_row(entity.key,label,flags);
        if(i==expand_parent_once_) expand_parent_once_=sdk::scene_end;
        if(ImGui::IsItemClicked()) selection=i;
      } else {
        ImGui::PushID(entity.key);
        const float label_offset=parent_type?ImGui::GetTreeNodeToLabelSpacing():0.0f;
        if(literal_selectable("##object",label.c_str(),selection==i,label_offset)) selection=i;
      }
      row_min=ImGui::GetItemRectMin();row_max=ImGui::GetItemRectMax();
      if(parent.empty()) ImGui::SetItemTooltip("%s%s%s%s\n%s",entity.key,entity.source?" · Read-only include":"",*entity.base?" · Prefab: ":"",entity.base,scene_.sources()[entity.source].path);
      else ImGui::SetItemTooltip("%s%s%s%s\n%s\nParent: %.*s",entity.key,entity.source?" · Read-only include":"",*entity.base?" · Prefab: ":"",entity.base,scene_.sources()[entity.source].path,int(parent.size()),parent.data());
      if(!prefabs && writable_ && entity.source==0 && (!sort_entities_by_name_ || parent_type) && ImGui::BeginDragDropSource()) {
        ImGui::SetDragDropPayload("SCENE_OBJECT_INDEX",&i,sizeof(i));ImGui::TextUnformatted(label.c_str());ImGui::EndDragDropSource();
      }
      if(!prefabs) drop_entity(i,row_min,row_max,writable_ && !sort_entities_by_name_ && entity.source==0,writable_ && parent_type!=nullptr);
      if(!prefabs && ImGui::BeginPopupContextItem()) {
        if(ImGui::IsWindowAppearing()) selection=i;
        if(ImGui::MenuItem("Frame in viewport")) {selection=i;frame_requested_=true;reveal_requested_=true;}
        const uint32_t previous=move_neighbor(i,-1),next=move_neighbor(i,1);
        if(ImGui::MenuItem("Move earlier",nullptr,false,writable_ && entity.source==0 && !sort_entities_by_name_ && previous!=sdk::scene_end)) {move_from=i;move_to=previous;}
        if(ImGui::MenuItem("Move later",nullptr,false,writable_ && entity.source==0 && !sort_entities_by_name_ && next!=sdk::scene_end)) {move_from=i;move_to=next+1;}
        if(parent_type && ImGui::MenuItem("Move to root",nullptr,false,writable_ && entity.source==0)) {reparent_child=i;reparent_target=sdk::scene_end;}
        if(ImGui::MenuItem("Move to folder...",nullptr,false,writable_ && entity.source==0)) folder_dialog=i;
#ifndef __EMSCRIPTEN__
        if(ImGui::MenuItem("Rename...",nullptr,false,writable_)) {
          const auto source=fs::u8path(scene_.sources()[entity.source].path).lexically_normal().generic_u8string();
          rename_request_=SceneRenameTarget{source,entity.key,entity.prefab};
        }
#endif
        if(ImGui::MenuItem("Delete",nullptr,false,writable_ && entity.source==0)) context_delete=i;
        ImGui::EndPopup();
      }
      if(reveal && selection==i) ImGui::SetScrollHereY(.5f);
      if(!expandable) ImGui::PopID();
      return expanded;
    };

    const auto draw_hierarchy_branch=[&](auto &&self,uint32_t object)->void {
      if(object>=object_count || !hierarchy.visible[object] || hierarchy.visited[object]) return;
      hierarchy.visited[object]=1;
      const bool expanded=draw_entity_row(object,has_visible_children(object));
      if(expanded) {
        for(uint32_t child=hierarchy.first_child[object];child!=sdk::scene_end;child=hierarchy.next_sibling[child])
          if(hierarchy.visible[child]) self(self,child);
        ImGui::TreePop();
      }
    };

    if(rows.empty()) ImGui::TextDisabled("%s",filter.empty()?(prefabs?"No prefabs.":"No placed entities."):"No matching objects.");
    else if(!prefabs) {
      struct GroupFolder {std::string name,path;std::vector<GroupFolder> children;std::vector<uint32_t> entities;};
      GroupFolder root;
      const auto &list=parent_type?hierarchy.order:rows;
      for(uint32_t i:list) {
        if(parent_type) {
          if(!hierarchy.visible[i]) continue;
          const uint32_t parent=hierarchy.parent[i];
          if(parent!=sdk::scene_end && parent!=i && hierarchy.visible[parent]) continue;
        }
        std::string_view path=scene_.entity_group(i);
        if(path.empty()) {root.entities.push_back(i);continue;}
        GroupFolder *folder=&root;
        while(!path.empty()) {
          const size_t slash=path.find('/');const auto part=path.substr(0,slash);
          auto child=std::find_if(folder->children.begin(),folder->children.end(),[&](const GroupFolder &candidate) {return std::string_view(candidate.name)==part;});
          if(child==folder->children.end()) {
            std::string nested=folder->path.empty()?std::string(part):folder->path+"/"+std::string(part);
            folder->children.push_back({std::string(part),std::move(nested),{},{}});child=folder->children.end()-1;
          }
          folder=&*child;
          if(slash==path.npos) break;
          path.remove_prefix(slash+1);
        }
        folder->entities.push_back(i);
      }
      const auto draw_folder=[&](auto &&self,GroupFolder &folder)->void {
        for(uint32_t i:folder.entities) {
          if(parent_type) draw_hierarchy_branch(draw_hierarchy_branch,i);
          else draw_entity_row(i,false);
        }
        for(auto &child:folder.children) {
          const bool open=disclosure_tree_row(child.path.c_str(),child.name,ImGuiTreeNodeFlags_DefaultOpen|ImGuiTreeNodeFlags_SpanAvailWidth|ImGuiTreeNodeFlags_FramePadding);
          if(writable_ && ImGui::BeginDragDropTarget()) {
            if(const auto *payload=ImGui::AcceptDragDropPayload("SCENE_OBJECT_INDEX");payload && payload->DataSize==sizeof(uint32_t)) {
              std::memcpy(&folder_child,payload->Data,sizeof(folder_child));folder_target=child.path;
            }
            ImGui::EndDragDropTarget();
          }
          ImGui::SetItemTooltip("Folder %s. Drop an entity here to move it into this folder.",child.path.c_str());
          if(open) {self(self,child);ImGui::TreePop();}
        }
      };
      draw_folder(draw_folder,root);
    } else for(uint32_t i:rows) draw_entity_row(i,false);
    if(context_delete!=sdk::scene_end) delete_entity(context_delete);
    if(folder_child<scene_.objects().size() && scene_.objects()[folder_child].source==0) set_folder(folder_child,folder_target);
    if(folder_dialog!=sdk::scene_end) {
      entity_group_key_=scene_.objects()[folder_dialog].key;
      const auto current=scene_.entity_group(folder_dialog);
      entity_group_draft_.assign(current.data(),current.size());entity_group_error_.clear();
      ImGui::OpenPopup("Move to folder");
    }
    if(ImGui::BeginPopup("Move to folder")) {
      uint32_t target=sdk::scene_end;
      for(uint32_t i=0;i<scene_.objects().size();++i) if(!scene_.objects()[i].prefab && entity_group_key_==scene_.objects()[i].key) {target=i;break;}
      if(target==sdk::scene_end) ImGui::CloseCurrentPopup();
      else {
        ImGui::Text("Folder for %s",*scene_.objects()[target].name?scene_.objects()[target].name:scene_.objects()[target].key);
        if(ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(ImGui::GetFontSize()*16);
        bool apply=ImGui::InputTextWithHint("##folder","Folder, use / to nest",&entity_group_draft_,ImGuiInputTextFlags_EnterReturnsTrue);
        if(ImGui::IsItemEdited()) entity_group_error_.clear();
        // Existing folders, so a typo never starts a second folder by accident.
        std::vector<std::string_view> folders;
        for(uint32_t i=0;i<scene_.objects().size();++i) if(const auto path=scene_.entity_group(i);!path.empty()) folders.push_back(path);
        std::sort(folders.begin(),folders.end());folders.erase(std::unique(folders.begin(),folders.end()),folders.end());
        for(const auto path:folders) {
          const std::string label(path);
          if(ImGui::Selectable(label.c_str(),std::string_view(entity_group_draft_)==path,ImGuiSelectableFlags_DontClosePopups)) {entity_group_draft_=label;apply=true;}
        }
        if(compact_button("Move")) apply=true;
        ImGui::SameLine();
        const bool clear=compact_button("No folder");
        ImGui::SameLine();
        if(compact_button("Cancel")) ImGui::CloseCurrentPopup();
        if(clear) {entity_group_draft_.clear();apply=true;}
        if(apply) {
          if(set_folder(target,entity_group_draft_)) ImGui::CloseCurrentPopup();
          else entity_group_error_=notice_;
        }
        if(!entity_group_error_.empty()) ImGui::TextWrapped("%s",entity_group_error_.c_str());
      }
      ImGui::EndPopup();
    }
    if(move_from!=sdk::scene_end && move_to!=sdk::scene_end) {
      std::string selected_key=selection<scene_.objects().size()?scene_.objects()[selection].key:"";
      if(edit([&](auto &error) {return scene_.move_entity(move_from,move_to,error);}))
        for(uint32_t i=0;i<scene_.objects().size();++i) if(!scene_.objects()[i].prefab && selected_key==scene_.objects()[i].key) {selection=i;break;}
    }
#ifndef __EMSCRIPTEN__
    if(reparent_child!=sdk::scene_end) reparent_entity(reparent_child,reparent_target);
#endif
    listed_selection_[prefabs?1:0]=selection;
  };
    const auto draw_inspector=[&] {
    if(selection>=scene_.objects().size() || scene_.objects()[selection].prefab!=prefabs) {
      ImGui::PushStyleColor(ImGuiCol_Text,ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
      ImGui::TextWrapped("Select an object to inspect its properties.");
      ImGui::PopStyleColor();
      return;
    }
    const auto index=selection;ImGui::PushID(scene_.objects()[index].key);
    const bool restore_inspector_scroll=inspector_scroll_pending_ && inspector_scroll_prefab_==prefabs &&
      scene_.objects()[index].key==inspector_scroll_key_;
    const float restore_scroll_y=inspector_scroll_y_;inspector_scroll_pending_=false;
    const auto &entity=scene_.objects()[index];
    const auto &source=scene_.sources()[entity.source];
    const bool distinct_name=*entity.name && std::string_view(entity.name)!=entity.key;
    ImGui::TextUnformatted(*entity.name?entity.name:entity.key);
    ImGui::SameLine();
    if(distinct_name) {
      if(entity.line) ImGui::TextDisabled("Key: %s · %s :%u",entity.key,source.path,entity.line);
      else ImGui::TextDisabled("Key: %s · %s",entity.key,source.path);
    } else {
      if(entity.line) ImGui::TextDisabled("· %s :%u",source.path,entity.line);
      else ImGui::TextDisabled("· %s",source.path);
    }
    ImGui::SetItemTooltip("Key: %s · source: %s",entity.key,source.path);
    if(!writable_ || entity.source!=0) {toolbar_next("Read-only");ImGui::TextDisabled("Read-only");}
    toolbar_next("...");
    if(compact_button("...")) ImGui::OpenPopup("Selected object actions");
    ImGui::SetItemTooltip("Object actions");
    ImGui::Separator();
    bool duplicate=false,remove=false;
    if(ImGui::BeginPopup("Selected object actions")) {
      ImGui::Text("%s: %s",prefabs?"Prefab":"Entity",scene_.objects()[index].key);
#ifndef __EMSCRIPTEN__
      draw_rename(index);
#endif
      if(!prefabs && writable_ && scene_.objects()[index].source==0) {
        duplicate=ImGui::MenuItem("Duplicate entity...");remove=ImGui::MenuItem("Delete entity");
      }
      ImGui::EndPopup();
    }
    if(duplicate) {object_key_.clear();action_error_.clear();ImGui::OpenPopup("Duplicate entity");}
    if(ImGui::BeginPopup("Duplicate entity")) {
      ImGui::Text("Duplicate: %s",scene_.objects()[index].key);
      if(ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
      const bool enter=ImGui::InputText("New key",&object_key_,ImGuiInputTextFlags_EnterReturnsTrue);
      if(ImGui::IsItemEdited()) action_error_.clear();
      const bool valid=!object_key_.empty() && object_key_.size()<sdk::string_field_size;ImGui::BeginDisabled(!valid);
      if((ImGui::Button("Create copy") || enter) && valid) {
        if(edit([&](auto &error) {return scene_.duplicate_entity(index,object_key_,error);})) {selected_=uint32_t(scene_.objects().size()-1);ImGui::CloseCurrentPopup();}
        else action_error_=notice_;
      }
      ImGui::EndDisabled();if(!action_error_.empty()) ImGui::TextWrapped("%s",action_error_.c_str());
      if(ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();ImGui::EndPopup();
    }
    if(remove) {
      delete_entity(index);
      ImGui::PopID();return;
    }
    if(selection==index) {
      draw_object(project.root(),documents,index);component_disclosure_=0;
      if(restore_inspector_scroll) ImGui::SetScrollY(restore_scroll_y);
      if(deferred_field_edit_) {
        auto deferred=std::move(*deferred_field_edit_);deferred_field_edit_.reset();
        const std::string_view value=deferred.value;
        if(!edit_scene_field(deferred.object,deferred.component,deferred.field,deferred.reset?nullptr:&value)) {
          const auto field=inline_fields_.find({deferred.object,deferred.component,deferred.field});
          if(field!=inline_fields_.end()) field->second.error=notice_;
        }
        ImGui::SetScrollY(deferred.scroll_y);
      }
    }
    ImGui::PopID();
    };
    split_pane(object_split_[prefabs?1:0],SplitOptions{"##object_splitter","Object navigation","Selected object properties",ImGui::GetFrameHeight()*2.5f,ImGui::GetFrameHeight()*4.0f,-1.0f},draw_list,draw_inspector);
  }

  void ScenePreview::refresh_layers(const Project &project) {
    finish_paint_stroke();map_->loaded=true;++map_->load_revision;
    map_->tileset.clear();map_->metadata_error.clear();map_->tile_properties.clear();map_->terrains.clear();map_->sidecar_writable=false;
    const auto path=scene_path(project.root(),map_->path.generic_u8string());
    map_->writable=!path.empty() && path==project.root()/map_->path;
    if(path.empty()) {if(map_only_) map_->metadata_error="Native map file is missing or outside this project.";return;}
    tiles().load(renderer_,project.root(),map_->path.generic_u8string());
    if(!tiles().map()) return;
    map_->tile_properties=tiles().properties();
    const auto sidecar=map_->sidecar_path();std::string sidecar_text;
    const auto sidecar_file=scene_path(project.root(),sidecar.generic_u8string());
    try {
      if(read_text(sidecar_file,sidecar_text,map_sidecar_limit)) {
        const auto association=nlohmann::json::parse(sidecar_text);
        if(!map_->sidecar_original) {
          map_->sidecar_original=sidecar_text;
        } else if(sidecar_text!=*map_->sidecar_original) throw std::runtime_error("Map sidecar changed on disk; reload before editing overrides.");
        map_->sidecar_writable=sidecar_file==project.root()/sidecar;
        if(association.contains("tileset")) map_->tileset=association.at("tileset").get<std::string>();
      }
      if(!map_->preferred_tileset.empty() && std::any_of(tiles().map()->tilesets.begin(),tiles().map()->tilesets.end(),[&](const auto &binding) {return binding.source==map_->preferred_tileset;})) map_->tileset=map_->preferred_tileset;
      if(map_->tileset.empty() && !tiles().map()->tilesets.empty()) map_->tileset=tiles().map()->tilesets.front().source;
      if(!map_->tileset.empty()) {
        std::string text;if(read_text(scene_path(project.root(),map_->tileset),text,map_sidecar_limit)) {
          sdk::TilesetDescriptor descriptor;
          if(const auto error=sdk::read_tileset_descriptor(nlohmann::json::parse(text),descriptor)) throw std::runtime_error(error);
          map_->terrains=std::move(descriptor.terrains);
          blit::TileRef first=1;for(const auto &set:tiles().map()->tilesets) if(set.source==map_->tileset) first=set.first_ref;
          if(first!=1) for(auto &terrain:map_->terrains) {for(auto &tile:terrain.tiles) tile.cell+=first-1;for(auto &color:terrain.colors) if(color.cell) color.cell+=first-1;}
        }
      }
    } catch(const std::exception &error) {map_->metadata_error=error.what();}
    if(map_->brush>=0 && !tiles().has_tile(blit::TileRef(map_->brush))) map_->brush=-1;
    if(map_->terrain_brush) {
      const auto found=std::find_if(map_->terrains.begin(),map_->terrains.end(),[&](const auto &set) {return set.name==map_->terrain_brush->name;});
      if(found!=map_->terrains.end() && map_->terrain_color<=found->colors.size()) map_->terrain_brush=*found;
      else {map_->terrain_brush.reset();map_->terrain_error="The selected terrain set changed. Select its brush again.";}
    }
  }

  void ScenePreview::map_history(bool redo) {
    finish_paint_stroke();
    auto &from = redo ? map_->redo : map_->undo;
    if(from.empty()) return;
    auto change = std::move(from.back());
    from.pop_back();
    auto &map = *tiles().map();
    if(change.properties) {
      auto &layer=map.layers.at(map.layer_order[change.layer]);const auto current=LayerProperties::read(layer);change.properties->write(layer);change.properties=current;
    } else if(!change.cells.empty()) {
      if(change.solidity) {
        for(auto &cell:change.cells) {const auto point=key_cell(cell.cell);const auto value=tiles().solidity(point);tiles().set_solidity(point,cell.solidity);cell.solidity=value;}
      } else {
        auto &layer = map.layers.at(map.layer_order[change.layer]);
        for(auto &cell : change.cells) {
          const auto point=key_cell(cell.cell);const auto tile=layer.tile_at(point);const auto transform=layer.transform_at(point);const bool stored=layer.stores_cell(point);
          restore_cell(map,map.layer_order[change.layer],point,cell.tile,cell.transform,cell.stored);
          cell.tile=tile;cell.transform=transform;cell.stored=stored;
        }
      }
    } else if(change.solidity) {
      const auto point=key_cell(change.cell);const auto value=tiles().solidity(point);tiles().set_solidity(point,*change.solidity);*change.solidity=value;
    } else if(change.order) {
      std::swap(map.layers.at(map.layer_order[change.layer]).layer, *change.order);
    } else if(change.added_layer.empty()) {
      auto &layer = map.layers.at(map.layer_order[change.layer]);
      const auto point=key_cell(change.cell);const auto tile=layer.tile_at(point);const auto transform=layer.transform_at(point);
      if(!map.set_tile(map.layer_order[change.layer],point,change.tile,change.transform)) {map_->save_error="Could not restore a native cell.";return;}
      change.tile=tile;change.transform=transform;
    } else if(redo) {
      tiles().append_layer(change.added_layer);
      map_->layer = map.layer_order.size() - 1;
    } else {
      tiles().pop_layer();
      map_->layer = change.layer;
    }
    std::swap(map_->revision, change.revision);
    std::swap(map_->edit_file(change).current, change.file_revision);
    (redo ? map_->undo : map_->redo).push_back(std::move(change));
    map_->save_error.clear();
    tiles().invalidate();
  }

  const char *ScenePreview::paint_problem() const {
    const auto *map=tiles().map();if(!map) return "No native map is available.";
    if(!map_->writable) return "This map is read-only.";
    if(map_->solid_brush) return map_->sidecar_writable?nullptr:"The native map sidecar is not editable; check its path and contents.";
    if(map_->layer>=map->layer_order.size()) return "Choose a paint target in Layers.";
    const auto &layer=map->layers.at(map->layer_order[map_->layer]);
    if(layer.kind!=blit::MapLayerKind::Tile) return "Choose a tile layer, not an image / object / group layer, to paint.";
    for(const auto *current=&layer;current;) {
      if(current->locked) return "The paint layer or a parent group is locked.";
      current=current->parent>=0?&map->layers.at(map->layer_order[size_t(current->parent)]):nullptr;
    }
    if(!tiles().visible(map_->layer)) return "Show the target layer in Layers to paint.";
    if(map_->terrain_brush) {
      for(const auto &tile:map_->terrain_brush->tiles) if(!tiles().has_tile(tile.cell)) return "A terrain variant has no art in this map. Select a matching tileset.";
      return nullptr;
    }
    if(map_->brush<0 || std::any_of(map_->stamp.tiles.begin(),map_->stamp.tiles.end(),[&](blit::TileRef tile) {return !tiles().has_tile(tile);})) return "Pick a native tile / Eraser, or right-click the map to sample.";
    return nullptr;
  }

  std::optional<blit::Point> ScenePreview::paint_target(double x,double y) const {
    const auto *map=tiles().map();if(!map || !std::isfinite(x) || !std::isfinite(y)) return std::nullopt;
    auto world=blit::MapProjectionPoint{x,y};if(!map_->solid_brush) world=tiles().layer_local(map_->layer,world);
    const auto cell=map->projection.pick(world.x,world.y);
    return editable_cell(*map,cell)?std::optional<blit::Point>(cell):std::nullopt;
  }

  const char *ScenePreview::solid_brush_status(double x,double y) const {
    if(!map_->solid_brush) return nullptr;const auto point=paint_target(x,y);if(!point) return nullptr;
    switch(tiles().solidity(*point)) {
      case sdk::SolidOverride::Solid:return "Solid override";
      case sdk::SolidOverride::Walkable:return "Walkable override";
      default:return "Inherits native tile solidity";
    }
  }

  void ScenePreview::paint_cell(double x,double y) {if(const auto point=paint_target(x,y)) paint_at(*point);}

  void ScenePreview::paint_at(blit::Point point) {
    auto *map=tiles().map();if(!map || !editable_cell(*map,point) || paint_problem() || !owns_paint_stroke()) return;
    if(map_->solid_brush) {
      const auto previous=tiles().solidity(point);if(previous==*map_->solid_brush) return;
      map_->record_paint({cell_key(point),0,0,previous});tiles().set_solidity(point,*map_->solid_brush);return;
    }
    auto &layer=map->layers.at(map->layer_order[map_->layer]);
    if(map_->terrain_brush) {
      int64_t left=std::max(int64_t(point.x)-1,int64_t(INT32_MIN)),top=std::max(int64_t(point.y)-1,int64_t(INT32_MIN));
      int64_t right=std::min(int64_t(point.x)+1,int64_t(INT32_MAX)),bottom=std::min(int64_t(point.y)+1,int64_t(INT32_MAX));
      if(!map->infinite) {left=std::max(left,int64_t(map->bounds.x));top=std::max(top,int64_t(map->bounds.y));right=std::min(right,int64_t(map->bounds.x)+map->bounds.w-1);bottom=std::min(bottom,int64_t(map->bounds.y)+map->bounds.h-1);}
      const int width=int(right-left+1),height=int(bottom-top+1);
      std::array<blit::TileRef,9> refs{};std::array<uint8_t,9> transforms{};
      for(int y=0;y<height;++y) for(int x=0;x<width;++x) {const blit::Point p(int(left+x),int(top+y));refs[size_t(y)*width+x]=layer.tile_at(p);transforms[size_t(y)*width+x]=layer.transform_at(p);}
      std::array<sdk::TerrainPaintChange,9> changes;size_t count=0;const char *error=nullptr;sdk::TerrainPaintIssue issue;
      if(!sdk::plan_terrain_paint(*map_->terrain_brush,refs.data(),transforms.data(),width,height,int(point.x-left),int(point.y-top),map_->terrain_color,changes,count,error,&issue)) {
        map_->terrain_error="Terrain '"+map_->terrain_brush->name+"': "+(error?error:"Cannot plan terrain dab.");
        if(std::any_of(issue.colors.begin(),issue.colors.end(),[](uint8_t color) {return color!=0;})) map_->terrain_error+=" Required: "+describe_terrain_tags(*map_->terrain_brush,issue.colors)+". Assign the missing transition in Tilesets.";
        return;
      }
      std::array<MapDocument::CellEdit,9> previous{};size_t applied=0;
      for(;applied<count;++applied) {
        const auto &change=changes[applied];const blit::Point p(int(left+change.cell%width),int(top+change.cell/width));
        previous[applied]={cell_key(p),layer.tile_at(p),layer.transform_at(p),sdk::SolidOverride::Inherit,layer.stores_cell(p)};
        if(!map->set_tile(map->layer_order[map_->layer],p,change.tile,change.transform)) break;
      }
      if(applied!=count) {
        while(applied) {const auto &old=previous[--applied];restore_cell(*map,map->layer_order[map_->layer],key_cell(old.cell),old.tile,old.transform,old.stored);}
        map_->terrain_error="Terrain dab exceeds native cell / chunk limits. No cells from this dab were changed.";return;
      }
      for(size_t i=0;i<count;++i) map_->record_paint(previous[i]);
      map_->terrain_error.clear();return;
    }
    if(!map_->stroke_origin) map_->stroke_origin=point;
    int64_t ax=point.x,ay=point.y;stroke_anchor(map_->stamp,map_->stroke_origin->x,map_->stroke_origin->y,point.x,point.y,ax,ay);
    visit_map_stamp(*map,map_->stamp,{ax,ay},[&](blit::Point cell,blit::TileRef tile) {paint_tile(cell,tile);});
  }

  void ScenePreview::paint_tile(blit::Point point,blit::TileRef tile) {
    auto &map=*tiles().map();auto &layer=map.layers.at(map.layer_order[map_->layer]);
    const auto previous=layer.tile_at(point);const auto transform=layer.transform_at(point);if(previous==tile && !transform) return;
    const bool stored=layer.stores_cell(point);
    if(!map.set_tile(map.layer_order[map_->layer],point,tile,0)) {map_->terrain_error="Native cell / chunk limit reached. Reduce the painted area or remove unused chunks.";return;}
    map_->record_paint({cell_key(point),previous,transform,sdk::SolidOverride::Inherit,stored});
  }

  // Rectangle and fill commit as one undo step. Solidity and terrain brushes dab
  // every covered cell; tile brushes repeat the stamp across the area.
  void ScenePreview::paint_rectangle(int x0,int y0,int x1,int y1) {
    auto *map=tiles().map();if(!map || paint_problem()) return;begin_paint_stroke();
    try {visit_map_rectangle(*map,map_->stamp,{x0,y0},{x1,y1},[&](blit::Point cell,blit::TileRef tile) {
      if(!map_->terrain_error.empty()) return;if(map_->solid_brush || map_->terrain_brush) paint_at(cell);else paint_tile(cell,tile);
    });} catch(const std::exception &error) {map_->terrain_error=error.what();}
    finish_paint_stroke();
  }

  void ScenePreview::paint_fill(int x,int y) {
    auto *map=tiles().map();if(!map || paint_problem()) return;
    try {map_flood(*map,map->layers.at(map->layer_order[map_->layer]),{x,y},map_->stamp,map_->flood_region);}
    catch(const std::exception &error) {map_->terrain_error=error.what();return;}
    begin_paint_stroke();
    for(const auto &[cell,tile]:map_->flood_region) {if(!map_->terrain_error.empty()) break;if(map_->solid_brush || map_->terrain_brush) paint_at(cell);else paint_tile(cell,tile);}
    finish_paint_stroke();
  }

  void ScenePreview::tool_shortcuts() {
    using Tool=MapDocument::Tool;const auto &io=ImGui::GetIO();
    if(!paint_mode() || io.WantTextInput || io.KeyCtrl) return;
    for(const auto &[key,tool]:{std::pair{ImGuiKey_B,Tool::Pencil},std::pair{ImGuiKey_R,Tool::Rectangle},std::pair{ImGuiKey_G,Tool::Fill}})
      if(ImGui::IsKeyPressed(key,false)) {finish_paint_stroke();map_->tool=tool;map_->drag_start.reset();}
    if(ImGui::IsKeyPressed(ImGuiKey_E,false)) select_brush(0);
  }

  void ScenePreview::paint_input(bool hovered,bool painting,bool active,bool released,double x,double y) {
    using Tool=MapDocument::Tool;const auto point=paint_target(x,y);
    if(hovered && active && point && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) map_->pick_start=std::make_pair(point->x,point->y);
    if(map_->pick_start && ImGui::IsMouseReleased(ImGuiMouseButton_Right)) {if(hovered && point) pick_stamp(map_->pick_start->first,map_->pick_start->second,point->x,point->y);map_->pick_start.reset();}
    if(!painting || (!ImGui::IsMouseDown(ImGuiMouseButton_Right) && !ImGui::IsMouseReleased(ImGuiMouseButton_Right))) map_->pick_start.reset();
    if(hovered && point && !paint_problem() && !map_->pick_start) {
      ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);const bool pressed=active && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
      switch(map_->tool) {
        case Tool::Pencil:if(pressed) begin_paint_stroke();if(owns_paint_stroke()) drag_paint(x,y,true);break;
        case Tool::Rectangle:if(pressed) map_->drag_start=std::make_pair(point->x,point->y);if(map_->drag_start && released) {paint_rectangle(map_->drag_start->first,map_->drag_start->second,point->x,point->y);map_->drag_start.reset();}break;
        case Tool::Fill:if(pressed) paint_fill(point->x,point->y);break;
      }
      if(const auto *status=solid_brush_status(x,y)) ImGui::SetTooltip("%s",status);
    } else if(owns_paint_stroke()) map_->stroke_last.reset();
    if(!painting || (!ImGui::IsMouseDown(ImGuiMouseButton_Left) && !released)) map_->drag_start.reset();
  }

  void ScenePreview::draw_tool_bar() {
    using Tool = MapDocument::Tool;
    struct Choice { const char *label, *tip; Tool tool; };
    static constexpr Choice choices[] = {
      {"Pencil", "Pencil (B): click or drag to paint the brush.", Tool::Pencil},
      {"Rect", "Rectangle (R): drag to fill an area with the brush.", Tool::Rectangle},
      {"Fill", "Fill (G): fill the connected area of matching tiles on the target layer.", Tool::Fill},
    };
    const auto highlight = ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive);
    for(const auto &choice : choices) {
      toolbar_next(choice.label);
      const bool active = map_->tool == choice.tool;
      if(active) ImGui::PushStyleColor(ImGuiCol_Button, highlight);
      if(compact_button(choice.label)) {
        finish_paint_stroke();
        map_->tool = choice.tool;
        map_->drag_start.reset();
      }
      if(active) ImGui::PopStyleColor();
      ImGui::SetItemTooltip("%s\nRight-click the map to pick a tile; right-drag to pick a stamp.", choice.tip);
    }
    if(map_->solid_brush || map_->terrain_brush || map_->brush < 0) return;
    const auto &stamp = map_->stamp;
    const float height = ImGui::GetFrameHeight(), cell = height / std::max(stamp.width, stamp.height);
    toolbar_next("",height);
    const auto origin = ImGui::GetCursorScreenPos();
    ImGui::Dummy({std::max(cell * stamp.width, height), height});
    auto &draw = *ImGui::GetWindowDrawList();
    draw.AddRectFilled(origin, {origin.x + cell * stamp.width, origin.y + cell * stamp.height}, ImGui::GetColorU32(ImGuiCol_FrameBg));
    for(int y = 0; y < stamp.height; ++y)
      for(int x = 0; x < stamp.width; ++x) {
        const ImVec2 a(origin.x + x * cell, origin.y + y * cell), b(a.x + cell, a.y + cell);
        if(const auto tile = stamp.at(x, y)) tiles().draw_tile(draw, tile, a, b);
        else draw.AddLine(a, b, IM_COL32(230, 90, 80, 255));
      }
    if(stamp.is_single()) ImGui::SetItemTooltip(stamp.at(0,0)?"Brush: native tile %u":"Brush: eraser",stamp.at(0,0));
    else ImGui::SetItemTooltip("Brush: %d x %d stamp", stamp.width, stamp.height);
  }

  void ScenePreview::draw_brush_preview(ImDrawList &draw,ImVec2 top,ImVec2 bottom,double x,double y) {
    const auto *map=tiles().map();const auto point=paint_target(x,y);if(!map || !point) return;
    const auto shift=map_->solid_brush?blit::MapProjectionPoint{}:tiles().layer_local(map_->layer,{});
    const auto polygon=[&](blit::Point cell,ImU32 fill,ImU32 edge) {
      std::array<blit::MapProjectionPoint,6> vertices;const auto count=map->projection.cell_polygon(cell,vertices);ImVec2 points[6];
      for(unsigned i=0;i<count;++i) points[i]=view_.to_screen(vertices[i].x-shift.x,vertices[i].y-shift.y);
      if(fill) draw.AddConvexPolyFilled(points,int(count),fill);draw.AddPolyline(points,int(count),edge,ImDrawFlags_Closed,1.5f);
    };
    const auto ghost=[&](blit::Point cell,blit::TileRef tile) {if(tile) tiles().draw_tile_at(draw,tile,cell,top,bottom,view_.x+shift.x,view_.y+shift.y,view_.scale(),IM_COL32(255,255,255,170));polygon(cell,tile?0:IM_COL32(230,90,80,70),IM_COL32_WHITE);};
    draw.PushClipRect(top,bottom,true);
    if(map_->drag_start || map_->pick_start) {
      const auto start=map_->pick_start?*map_->pick_start:*map_->drag_start;
      const uint64_t width=uint64_t(std::abs(int64_t(point->x)-start.first))+1,height=uint64_t(std::abs(int64_t(point->y)-start.second))+1;
      if(width<=4096/height) visit_map_rectangle(*map,map_->stamp,{start.first,start.second},*point,[&](blit::Point cell,blit::TileRef tile) {if(map_->pick_start || map_->solid_brush || map_->terrain_brush) polygon(cell,IM_COL32(90,200,255,50),IM_COL32_WHITE);else ghost(cell,tile);});
      else {polygon({start.first,start.second},0,IM_COL32_WHITE);polygon(*point,0,IM_COL32_WHITE);}
    } else if(map_->solid_brush || map_->terrain_brush) polygon(*point,IM_COL32(255,164,57,90),IM_COL32_WHITE);
    else if(map_->brush>=0) {
      int64_t ax=point->x,ay=point->y;if(owns_paint_stroke() && map_->stroke_origin) stroke_anchor(map_->stamp,map_->stroke_origin->x,map_->stroke_origin->y,point->x,point->y,ax,ay);
      visit_map_stamp(*map,map_->stamp,{ax,ay},ghost);
    }
    draw.PopClipRect();
  }

  void ScenePreview::pick_stamp(int x0,int y0,int x1,int y1) {
    const auto *map=tiles().map();if(!map || map_->layer>=map->layer_order.size()) return;
    try {
      auto stamp=map_stamp(*map,map->layers.at(map->layer_order[map_->layer]),{x0,y0},{x1,y1});
      if(stamp.is_single() && !stamp.at(0,0)) {
        int32_t front=INT32_MAX;blit::TileRef picked=0;
        for(size_t i=map->layer_order.size();i-- >0;) {const auto &layer=map->layers.at(map->layer_order[i]);const auto tile=layer.tile_at({x0,y0});if(tile && tiles().visible(i) && layer.layer<=front) {front=layer.layer;picked=tile;}}
        stamp=TileStamp::single(picked);
      }
      select_stamp(stamp);
    } catch(const std::exception &error) {map_->terrain_error=error.what();}
  }

  void ScenePreview::begin_paint_stroke() {finish_paint_stroke();map_->terrain_error.clear();map_->stroke_owner=this;touch_paint_stroke();}

  void ScenePreview::finish_paint_stroke() { map_->finish_stroke(); }
  bool ScenePreview::owns_paint_stroke() const { return map_->stroke_owner == this; }
  void ScenePreview::touch_paint_stroke() {
    if(owns_paint_stroke()) map_->stroke_frame = ImGui::GetFrameCount();
  }

  void ScenePreview::drag_paint(double x,double y,bool connected) {
    if(!owns_paint_stroke()) return;const auto point=paint_target(x,y);
    if(!connected || !point) map_->stroke_last.reset();if(!point) return;
    if(map_->stroke_last && point->x==map_->stroke_last->x && point->y==map_->stroke_last->y) return;
    auto previous=map_->stroke_last.value_or(*point);
    const int64_t dx=std::abs(int64_t(point->x)-previous.x),dy=-std::abs(int64_t(point->y)-previous.y);
    if(std::max(dx,-dy)>65536) {map_->terrain_error="Pointer jump exceeds the stroke limit. Release and start a new stroke.";finish_paint_stroke();return;}
    const int sx=previous.x<point->x?1:-1,sy=previous.y<point->y?1:-1;int64_t error=dx+dy;
    for(;;) {
      paint_at(previous);if(!map_->terrain_error.empty()) {finish_paint_stroke();return;}
      if(previous.x==point->x && previous.y==point->y) break;
      const auto twice=2*error;if(twice>=dy) {error+=dy;previous.x+=sx;}if(twice<=dx) {error+=dx;previous.y+=sy;}
    }
    map_->stroke_last=*point;
  }

  void ScenePreview::draw_layers(const Project &project) {
    prepare_map(project);
    const char *map_label=map_->display_path.c_str()+(map_->display_path.find_last_of('/')+1);
    ImGui::TextUnformatted(map_label);ImGui::SetItemTooltip("Map: %s",map_->display_path.c_str());
    ImGui::SameLine();ImGui::TextDisabled("%s",dirty(true)?"Unsaved":"Saved");
    if(!map_only_) {ImGui::SameLine();if(ImGui::Checkbox("Entities",&show_entities_)) dragging_=sdk::scene_end;ImGui::SetItemTooltip("Show entities on the map.");}
    auto *map=tiles().map();if(!map) {ImGui::TextWrapped("%s",tiles().error().empty()?"No native map for this scene.":tiles().error().c_str());return;}
    if(!tiles().data().diagnostics.empty()) {
      if(ImGui::TreeNodeEx("Native map diagnostics",0,"%zu native asset diagnostics",tiles().data().diagnostics.size())) {
        for(const auto &message:tiles().data().diagnostics) ImGui::TextWrapped("%s",message.c_str());ImGui::TreePop();
      }
    }
    if(*map_->path.begin()=="generated") {ImGui::TextWrapped("Generated native · edits block reimport");ImGui::SetItemTooltip("Intentional native edits are protected: reimport refuses modified outputs. Keep the Tiled source, or use Project Files Copy / Paste for a deliberate native fork and its dependencies. No Tiled roundtrip.");}
    if(!map_->layer_error.empty()) ImGui::TextWrapped("%s",map_->layer_error.c_str());
    const auto previous=map_->layer;
    const auto &style=ImGui::GetStyle();
    const float rows=std::max(1.0f,static_cast<float>(std::min<size_t>(map->layer_order.size(),7)));
    const float row_height=ImGui::GetFrameHeight();
    const float list_content=ImGui::GetFrameHeightWithSpacing()+rows*(row_height+style.ItemSpacing.y)+
                             style.ItemSpacing.y+2*style.WindowPadding.y+2*style.ChildBorderSize;
    const auto draw_list=[&] {
      ImGui::TextUnformatted("Map layers");
      const char *paint_layer=map_->solid_brush?"Logical solidity":map_->layer<map->layer_order.size()?map->layer_order[map_->layer].c_str():"Choose a tile layer";
      const std::string paint_label=std::string("· Paint: ")+paint_layer;
      toolbar_next(paint_label.c_str());
      ImGui::TextDisabled("%s",paint_label.c_str());
      toolbar_next("+ Layer");
      ImGui::BeginDisabled(!map_->writable);
      if(compact_button("+ Layer")) {map_->new_layer.clear();map_->layer_error.clear();ImGui::OpenPopup("New map layer");}
      ImGui::SetItemTooltip("Add a tile layer.");
      ImGui::EndDisabled();
      if(ImGui::BeginPopup("New map layer")) {
        if(ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        const bool enter=ImGui::InputText("Layer name",&map_->new_layer,ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::BeginDisabled(map_->new_layer.empty());
        if((ImGui::Button("Create") || enter) && !map_->new_layer.empty()) {
          try {tiles().append_layer(map_->new_layer);map_->record_edit({map_->layer,0,0,0,0,map_->new_layer});map_->layer=map->layer_order.size()-1;ImGui::CloseCurrentPopup();}
          catch(const std::exception &error) {map_->layer_error=error.what();}
        }
        ImGui::EndDisabled();
        if(ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
        if(!map_->layer_error.empty()) ImGui::TextWrapped("%s",map_->layer_error.c_str());
        ImGui::EndPopup();
      }
      if(map->layer_order.empty()) ImGui::TextDisabled("No map layers.");
      else tiles().draw_layers(map_->layer);
      if(map_->layer!=previous) finish_paint_stroke();
    };
    const auto draw_properties=[&] {
      ImGui::TextUnformatted("Layer properties");
      if(map_->layer>=map->layer_order.size()) {
        wrapped_hint("Select a map layer to edit its properties.");
        return;
      }
    auto &layer=map->layers.at(map->layer_order[map_->layer]);
    wrapped_hint("%s · %s · %s",layer.name.empty()?map->layer_order[map_->layer].c_str():layer.name.c_str(),layer.kind==blit::MapLayerKind::Tile?"Tile":layer.kind==blit::MapLayerKind::Image?"Image":layer.kind==blit::MapLayerKind::Object?"Object":"Group",map_->writable?"Editable native map":"Read-only source");
    ImGui::BeginDisabled(!map_->writable);
    // Numeric boxes edit the layer that was showing when their typing began, so switching layers mid-edit cannot send a
    // value to a different layer. Ownership moves only while no box holds unapplied text.
    const bool typing=numeric_pending("##Order")||numeric_pending("##Opacity")||numeric_pending("##Offset X")||
                      numeric_pending("##Offset Y")||numeric_pending("##Parallax X")||numeric_pending("##Parallax Y");
    if(!typing) map_->number_owner=map_->layer;
    const size_t owner=std::min(map_->number_owner,map->layer_order.size()-1);
    auto &target=map->layers.at(map->layer_order[owner]);
    const auto props=LayerProperties::read(target);
    // Every discrete property change is one Undo step. The mutator runs on the owning layer's current state.
    const auto edit=[&](const auto &mutate) {
      auto next=LayerProperties::read(target);
      const auto before=next;
      mutate(next);
      if(next==before) return;
      MapDocument::TileEdit undo{owner,0,0,0};undo.properties=before;map_->record_edit(std::move(undo));
      next.write(target);tiles().invalidate();
    };
    ImGui::TextUnformatted("Order");
    int32_t order_next=target.layer;
    if(numeric_edit<int32_t>("##Order",sdk::FieldType::Int32,int32_t(target.layer),order_next) && order_next!=target.layer) {
      map_->record_edit({owner,0,0,0,0,{},target.layer});target.layer=order_next;tiles().invalidate();
    }
    bool visible=props.visible;
    if(ImGui::Checkbox("Authored visible",&visible)) edit([&](LayerProperties &p) {p.visible=visible;});
    bool locked=props.locked;
    if(ImGui::Checkbox("Locked for painting",&locked)) edit([&](LayerProperties &p) {p.locked=locked;});
    ImGui::TextUnformatted("Opacity");
    float opacity=props.opacity;
    if(numeric_edit<float>("##Opacity",sdk::FieldType::Float,props.opacity,opacity,-1.0f,0.01f,0.0,1.0)) edit([&](LayerProperties &p) {p.opacity=opacity;});
    ImGui::TextUnformatted("Offset XY (projected px)");
    float offset[]{props.offset.x,props.offset.y};
    if(numeric_pair<float>("##Offset X","##Offset Y",sdk::FieldType::Float,offset,0.5f)) edit([&](LayerProperties &p) {p.offset=blit::Vec2(offset[0],offset[1]);});
    ImGui::TextUnformatted("Parallax XY");
    float parallax[]{props.parallax.x,props.parallax.y};
    if(numeric_pair<float>("##Parallax X","##Parallax Y",sdk::FieldType::Float,parallax,0.01f)) edit([&](LayerProperties &p) {p.parallax=blit::Vec2(parallax[0],parallax[1]);});
    ImGui::TextUnformatted("Tint / alpha");
    // Apply commits the colour as one Undo step; Cancel, Escape, or clicking away discards the draft.
    float rgba[]{float(props.tint>>24)/255,float((props.tint>>16)&255)/255,float((props.tint>>8)&255)/255,float(props.tint&255)/255};
    if(color_edit_button("##Tint / alpha",rgba)) edit([&](LayerProperties &p) {p.tint=(uint32_t(std::lround(rgba[0]*255))<<24)|(uint32_t(std::lround(rgba[1]*255))<<16)|(uint32_t(std::lround(rgba[2]*255))<<8)|uint32_t(std::lround(rgba[3]*255));});
    ImGui::TextUnformatted("Blend");ImGui::SetNextItemWidth(-FLT_MIN);
    if(ImGui::BeginCombo("##Blend",props.blend.c_str())) {
      for(const auto *name:{"normal","add","multiply","screen","overlay","darken","lighten","color-dodge","color-burn","hard-light","soft-light","difference","exclusion"}) if(ImGui::Selectable(name,props.blend==name)) edit([&](LayerProperties &p) {p.blend=name;});
      ImGui::EndCombo();
    }
    ImGui::TextWrapped("Numbers commit on Enter or focus loss. Each committed change is one Undo step.");
    ImGui::EndDisabled();
    if(ImGui::TreeNode("Advanced / retained source metadata")) {ImGui::TextWrapped("%s",layer.metadata.empty()?"No layer metadata.":layer.metadata.c_str());ImGui::TreePop();}
    };
    split_pane(layer_split_,SplitOptions{"##layer_splitter","Map layers","Layer properties",list_content,ImGui::GetFrameHeight()*4.0f,list_content},draw_list,draw_properties);
  }
}
