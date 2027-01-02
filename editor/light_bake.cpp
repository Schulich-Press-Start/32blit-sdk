#include "light_bake.hpp"

#include "component_setup.hpp"
#include "registry.hpp"
#include "../libs/game_scene/day_cycle_3d.hpp"
#include "../libs/world/three_d_components.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <utility>

namespace editor {
  namespace {
    bool has(const sdk::SceneDocument &scene, uint32_t object, const char *component) {
      const auto id = scene.type_id(component);
      return id != UINT16_MAX && scene.has_component(scene.objects()[object], id);
    }

    std::string_view value(const sdk::SceneDocument &scene, uint32_t object, const char *component, const char *field,
                           std::string_view otherwise) {
      const auto *text = component_value(scene, scene.objects()[object], component, field);
      return text ? std::string_view(text) : otherwise;
    }

    bool enabled(const sdk::SceneDocument &scene, uint32_t object, const char *component, const char *field = "enabled") {
      const auto text = value(scene, object, component, field, "true");
      return text == "true" || text == "1";
    }

    // Why the entity moves while the game runs, directly or with a parent; empty when it stays put.
    std::string movement(const sdk::SceneDocument &scene, uint32_t object) {
      // A cycle cannot be longer than the scene, so the bound also stops a broken hierarchy.
      for(size_t depth = 0; object != sdk::scene_end && depth <= scene.objects().size(); ++depth) {
        for(const char *component : {"Motion3D", "RigidBody3D", "CharacterController3D", "CameraRig3D"}) {
          if(!has(scene, object, component) || !enabled(scene, object, component)) continue;
          if(std::string_view(component) == "RigidBody3D" && value(scene, object, component, "mode", "1") == "0") continue;
          return depth ? std::string("It moves with ") + scene.objects()[object].key + ", which has " + component + "."
                       : std::string("It moves: it has ") + component + ".";
        }
        const auto parent = value(scene, object, "Parent3D", "parent", "");
        object = parent.size() > 1 && parent.front() == '@' ? scene.find_object(parent.substr(1), false) : sdk::scene_end;
      }
      return {};
    }

    std::string mesh_reason(const sdk::SceneDocument &scene, uint32_t object) {
      if(scene.objects()[object].source != 0) return "It belongs to an included scene. Open that scene to bake it.";
      if(value(scene, object, "MeshRenderer3D", "lighting", "2") == "0") return "It is already Unlit, so no light falls on it.";
      if(has(scene, object, "Animator3D")) return "Its mesh is animated.";
      if(has(scene, object, "UvScroll3D")) return "Its texture scrolls.";
      if(value(scene, object, "MeshRenderer3D", "held_in_front", "false") == "true") return "It is held in front of the camera and moves with it.";
      if(has(scene, object, "Lod3D")) return "It has Lod3D, whose other meshes would stay lit.";
      return movement(scene, object);
    }

    // The same two calls with which Scene3D turns the sky's settings into light.
    LightBakeSky sky_light(const sdk::SceneDocument &scene, uint32_t object) {
      const sdk::Sky3D defaults;
      const auto number = [&](const char *field, float otherwise) {
        float result = otherwise;
        if(const auto *text = component_value(scene, scene.objects()[object], "Sky3D", field)) sdk::parse_value(sdk::FieldType::Float, text, &result);
        return result;
      };
      auto day = sdk::day_state3d(number("time", defaults.time), number("sunset_yaw", defaults.sunset_yaw));
      sdk::set_clouds3d(day, number("clouds", defaults.clouds));
      const auto &direction = day.light_direction;
      const auto &color = day.light_color;
      return {{direction.x, direction.y, direction.z}, {color.r, color.g, color.b}, day.light_strength, day.ambient};
    }

    // The number after `name` in the baker's output; 0 when it is not there.
    float number_after(std::string_view text, std::string_view name) {
      const auto at = text.find(name);
      return at == text.npos ? 0 : std::strtof(std::string(text.substr(at + name.size(), 32)).c_str(), nullptr);
    }
  }

  LightBakePlan plan_light_bake(const sdk::SceneDocument &scene) {
    LightBakePlan plan;
    for(uint32_t i = 0; i < scene.objects().size(); ++i) {
      const auto &object = scene.objects()[i];
      if(object.prefab) continue;
      if(has(scene, i, "MeshRenderer3D") && !value(scene, i, "MeshRenderer3D", "mesh", "").empty())
        plan.meshes.push_back({object.key, mesh_reason(scene, i)});
      if(has(scene, i, "Sky3D") && enabled(scene, i, "Sky3D") && enabled(scene, i, "Sky3D", "drive_light")) plan.sky = sky_light(scene, i);
      if(has(scene, i, "Sky3D") && enabled(scene, i, "Sky3D") && number_after(value(scene, i, "Sky3D", "day_seconds", "0"), "") > 0)
        plan.warning = std::string(object.key) + " has a Sky3D whose day_seconds is above 0. Baked light keeps one time of day while the sky changes.";
      // Spot lights also shine on baked meshes while the game runs, so baking one would light them twice.
      if(has(scene, i, "Light3D") && value(scene, i, "Light3D", "kind", "0") != "2" && enabled(scene, i, "Light3D")) plan.lights.push_back({object.key, movement(scene, i)});
    }
    return plan;
  }

  std::string baked_scene_path(const std::string &scene) {
    const auto path = std::filesystem::u8path(scene);
    return (path.parent_path() / (path.stem().u8string() + "_baked.scene")).generic_u8string();
  }

  std::vector<std::string> light_bake_arguments(const LightBakeOptions &options, const std::filesystem::path &root, bool dry_run) {
    const auto number = [](double value) {
      char text[32];
      std::snprintf(text, sizeof(text), "%.6g", value);
      return std::string(text);
    };
    std::vector<std::string> args{"bake-lights", options.scene};
    args.insert(args.end(), options.entities.begin(), options.entities.end());
    // One detail setting scales both densities, as the baker's own suggestion for a bake that is too large does.
    args.insert(args.end(), {"--project-dir", root.u8string(), "--output", baked_scene_path(options.scene), "--density", number(options.detail),
                             "--min-density", number(options.detail * 8.0), "--budget-kib", std::to_string(options.budget_kib)});
    for(const auto &light : options.excluded_lights) args.insert(args.end(), {"--exclude-light", light});
    if(const auto &sky = options.sky) {
      args.push_back("--sky-light");
      // Fixed notation: Python's argument parser takes -1e-05 for an option.
      const auto fixed = [](float value) {
        char text[32];
        std::snprintf(text, sizeof(text), "%.6f", double(value));
        return std::string(text);
      };
      for(const float axis : sky->direction) args.push_back(fixed(axis));
      for(const int channel : sky->color) args.push_back(std::to_string(channel));
      args.insert(args.end(), {fixed(sky->strength), fixed(sky->ambient)});
    }
    if(options.shadows) args.push_back("--shadows");
    if(dry_run) args.push_back("--dry-run");
    return args;
  }

  LightBake::Result light_bake_result(std::string_view log, int exit_code, bool dry_run) {
    LightBake::Result result;
    result.ok = exit_code == 0;
    result.dry_run = dry_run;
    const auto line_with = [&](std::string_view start) {
      const auto at = log.find(start);
      if(at == log.npos) return std::string();
      auto line = log.substr(at + start.size(), log.find_first_of("\r\n", at) - at - start.size());
      return std::string(line);
    };
    if(result.ok) {
      result.message = line_with("texture memory: ");
      return result;
    }
    if(log.find("ModuleNotFoundError") != log.npos || log.find("ImportError") != log.npos) {
      result.message = "Baking needs the SDK's Python tools. Run this once, with the same Python, then try again:\n"
                       "python -m pip install -e tools/blit-tools";
      return result;
    }
    result.message = line_with("blit: ");
    // The tool's errors continue its name; here they stand alone.
    if(result.message.substr(0, 4) == "the ")
      result.message.front() = 'T';
    if(const auto at = result.message.find("; --density "); at != std::string::npos) {
      result.fitting_detail = number_after(result.message, "--density ");
      result.message.erase(at);
      result.message += '.';
    }
    if(result.message.empty())
      result.message = log.empty() ? "The light baker stopped with code " + std::to_string(exit_code) + "." : std::string(log);
    return result;
  }

  void LightBake::start(const LightBakeOptions &options, const std::filesystem::path &root, const std::filesystem::path &sdk_root,
                        const std::string &python, bool dry_run) {
    const auto script = sdk_root / "tools/blit-tools/blit_tools.py";
    if(!std::filesystem::is_regular_file(script))
      throw std::runtime_error("The SDK folder does not contain tools/blit-tools/blit_tools.py.");
    if(python.empty()) throw std::runtime_error("Enter the Python program to run, such as python.");
    std::vector<std::string> args{python, script.u8string()};
    for(auto &argument : light_bake_arguments(options, root, dry_run)) args.push_back(std::move(argument));
    log_.clear();
    dry_run_ = dry_run;
    process_.start(root, args);
  }

  std::optional<LightBake::Result> LightBake::tick() {
    if(!active()) return std::nullopt;
    log_ += process_.read_log();
    const auto code = process_.poll();
    if(!code) return std::nullopt;
    log_ += process_.read_log();
    return light_bake_result(log_, *code, dry_run_);
  }
}
