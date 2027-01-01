#include "scene_preview_internal.hpp"
#include "file_watcher.hpp"

#include <imgui.h>
#include <algorithm>
#include <deque>
#include <map>
#include <stdexcept>

namespace editor {
  ScenePreview::SpritePreview &ScenePreview::sprite_descriptor(const fs::path &root, std::string_view asset, bool inspect) {
    // The canvas uses cached data; visible inspector fields check each descriptor once per frame.
    const auto frame = ImGui::GetFrameCount();
    const auto found = sprite_previews_.find(asset);
    if(found != sprite_previews_.end() && (!inspect || found->second.checked_frame == frame)) return found->second;
    auto &preview = found == sprite_previews_.end() ? sprite_previews_[std::string(asset)] : found->second;
    preview.checked_frame = frame;
    fs::path path;
    try { path = scene_path(root, std::string(asset) + ".sprite.json"); }
    // An authored byte string need not be a valid filesystem path.
    catch(const std::system_error &) {}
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
    const auto changes = project_files_changed.load();
    if(!first && now < asset.next_check && changes == asset.files_seen) return asset;
    asset.next_check = now + 1.0;
    asset.files_seen = changes;
    const auto stamp = [&](std::string_view name) {
      DoorSourceStamp source;
      try { source.file = scene_path(root, name); }
      // An authored byte string need not be a valid filesystem path.
      catch(const std::system_error &) {}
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
    const auto changes = project_files_changed.load();
    if(!first && !refresh && now < destination.next_check && changes == destination.files_seen) return destination;
    destination.next_check = now + 1.0;
    destination.files_seen = changes;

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
}
