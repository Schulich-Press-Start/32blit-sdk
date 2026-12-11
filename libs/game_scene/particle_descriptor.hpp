#pragma once

#include "engine/particle.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <stdexcept>

namespace sdk::detail {
  inline blit::ParticleConfig read_particle_config(const nlohmann::json &json) {
    using Json = nlohmann::json;
    if(!json.is_object()) throw std::runtime_error("Expected a particle configuration object.");
    blit::ParticleConfig c;
    const auto scalar = [](const Json &value, const char *key) {
      if(!value.is_number()) throw std::runtime_error(std::string("Expected finite number for particles.") + key + ".");
      const auto number = value.get<double>();
      if(!std::isfinite(number) || std::abs(number) > 1e9) throw std::runtime_error(std::string("Invalid particles.") + key + ".");
      return float(number);
    };
    const auto integer_in = [&](const Json &object, const char *key, uint32_t &out) {
      const auto it = object.find(key);
      if(it == object.end()) return;
      if(!it->is_number_integer() || it->get<double>() < 0 || it->get<double>() > UINT32_MAX)
        throw std::runtime_error(std::string("Expected nonnegative integer for particles.") + key + ".");
      out = it->get<uint32_t>();
    };
    const auto integer = [&](const char *key, uint32_t &out) { integer_in(json, key, out); };
    const auto number_in = [&](const Json &object, const char *key, float &out) {
      if(const auto it = object.find(key); it != object.end()) out = scalar(*it, key);
    };
    const auto number = [&](const char *key, float &out) { number_in(json, key, out); };
    const auto pair_in = [&](const Json &object, const char *key, float &a, float &b) {
      if(const auto it = object.find(key); it != object.end()) {
        if(!it->is_array() || it->size() != 2) throw std::runtime_error(std::string("Expected two numbers for particles.") + key + ".");
        a = scalar((*it)[0], key); b = scalar((*it)[1], key);
      }
    };
    const auto pair = [&](const char *key, float &a, float &b) { pair_in(json, key, a, b); };
    const auto color_in = [&](const Json &object, const char *key, blit::ParticleColor &out) {
      if(const auto it = object.find(key); it != object.end()) {
        if(!it->is_array() || it->size() != 4) throw std::runtime_error(std::string("Expected RGBA bytes for particles.") + key + ".");
        uint8_t channels[4];
        for(size_t i = 0; i < 4; ++i) {
          if(!(*it)[i].is_number_integer() || (*it)[i].get<double>() < 0 || (*it)[i].get<double>() > 255)
            throw std::runtime_error(std::string("Expected RGBA bytes for particles.") + key + ".");
          channels[i] = (*it)[i].get<uint8_t>();
        }
        out = {channels[0], channels[1], channels[2], channels[3]};
      }
    };
    const auto color = [&](const char *key, blit::ParticleColor &out) { color_in(json, key, out); };
    // Nested objects accept only their own keys, so a misspelling is an error rather than an inert setting.
    const auto object_with = [](const Json &value, const char *name, std::initializer_list<const char *> keys) {
      if(!value.is_object()) throw std::runtime_error(std::string("Expected an object for particles.") + name + ".");
      for(auto it = value.begin(); it != value.end(); ++it)
        if(std::none_of(keys.begin(), keys.end(), [&](const char *key) { return it.key() == key; }))
          throw std::runtime_error(std::string("Unknown particles.") + name + " field '" + it.key() + "'.");
    };
    const auto list = [](const Json &value, const char *name) {
      if(!value.is_array() || value.size() > 4) throw std::runtime_error(std::string("Expected up to four entries for particles.") + name + ".");
    };
    // Reject misspelled operations instead of silently publishing an inert authoring control.
    for(auto it = json.begin(); it != json.end(); ++it) {
      const auto &k = it.key();
      if(k != "capacity" && k != "burst" && k != "duration_ms" && k != "shape" && k != "radius" &&
         k != "half_extents" && k != "rate" && k != "lifetime_ms" && k != "speed" && k != "direction" &&
         k != "velocity_x" && k != "velocity_y" &&
         k != "gravity" && k != "drag" && k != "size" && k != "end_size" && k != "rotation" &&
         k != "angular_velocity" && k != "color" && k != "end_color" && k != "color_stops" && k != "wind" && k != "ground")
        throw std::runtime_error("Unknown particle operation '" + k + "'.");
    }
    integer("capacity", c.capacity); integer("burst", c.burst); integer("duration_ms", c.duration_ms);
    if(const auto it = json.find("shape"); it != json.end()) {
      if(*it == "point") c.shape = blit::ParticleShape::Point;
      else if(*it == "circle") c.shape = blit::ParticleShape::Circle;
      else if(*it == "rectangle") c.shape = blit::ParticleShape::Rectangle;
      else throw std::runtime_error("Particle shape must be point, circle, or rectangle.");
    }
    number("radius", c.radius); number("rate", c.rate); number("drag", c.drag); number("end_size", c.end_size);
    pair("half_extents", c.half_extents.x, c.half_extents.y);
    pair("gravity", c.gravity.x, c.gravity.y);
    pair("lifetime_ms", c.lifetime_ms.min, c.lifetime_ms.max);
    pair("speed", c.speed.min, c.speed.max); pair("direction", c.direction.min, c.direction.max);
    pair("velocity_x", c.velocity_x.min, c.velocity_x.max); pair("velocity_y", c.velocity_y.min, c.velocity_y.max);
    pair("size", c.size.min, c.size.max); pair("rotation", c.rotation.min, c.rotation.max);
    pair("angular_velocity", c.angular_velocity.min, c.angular_velocity.max);
    color("color", c.color); color("end_color", c.end_color);
    if(const auto it = json.find("color_stops"); it != json.end()) {
      list(*it, "color_stops");
      for(const auto &entry : *it) {
        object_with(entry, "color_stops", {"at", "color"});
        if(!entry.contains("at") || !entry.contains("color")) throw std::runtime_error("Each particles.color_stops entry needs 'at' and 'color'.");
        auto &stop = c.color_stops[c.color_stop_count++];
        number_in(entry, "at", stop.at);
        color_in(entry, "color", stop.color);
      }
    }
    if(const auto it = json.find("wind"); it != json.end()) {
      object_with(*it, "wind", {"amplitude", "period_ms", "phase_ms"});
      pair_in(*it, "amplitude", c.wind.amplitude.x, c.wind.amplitude.y);
      integer_in(*it, "period_ms", c.wind.period_ms);
      integer_in(*it, "phase_ms", c.wind.phase_ms);
    }
    if(const auto it = json.find("ground"); it != json.end()) {
      object_with(*it, "ground", {"y", "restitution", "slide", "splash", "blocks"});
      c.ground.enabled = true;
      number_in(*it, "y", c.ground.y);
      pair_in(*it, "restitution", c.ground.restitution.min, c.ground.restitution.max);
      number_in(*it, "slide", c.ground.slide);
      pair_in(*it, "splash", c.ground.splash.min, c.ground.splash.max);
      if(const auto blocks = it->find("blocks"); blocks != it->end()) {
        list(*blocks, "ground.blocks");
        for(const auto &entry : *blocks) {
          object_with(entry, "ground.blocks", {"x", "top"});
          if(!entry.contains("x") || !entry.contains("top")) throw std::runtime_error("Each particles.ground.blocks entry needs 'x' and 'top'.");
          auto &block = c.ground.blocks[c.ground.block_count++];
          pair_in(entry, "x", block.left, block.right);
          number_in(entry, "top", block.top);
        }
      }
    }
    if(!blit::valid_particle_config(c)) throw std::runtime_error("Particle configuration exceeds its finite range or pool/lifetime limits.");
    return c;
  }

  inline nlohmann::json write_particle_config(const blit::ParticleConfig &c) {
    if(!blit::valid_particle_config(c)) throw std::runtime_error("Invalid particle configuration.");
    nlohmann::json json = {{"capacity", c.capacity}, {"burst", c.burst}, {"duration_ms", c.duration_ms},
      {"shape", c.shape == blit::ParticleShape::Point ? "point" : c.shape == blit::ParticleShape::Circle ? "circle" : "rectangle"},
      {"radius", c.radius}, {"half_extents", {c.half_extents.x, c.half_extents.y}}, {"rate", c.rate},
      {"lifetime_ms", {c.lifetime_ms.min, c.lifetime_ms.max}}, {"speed", {c.speed.min, c.speed.max}},
      {"direction", {c.direction.min, c.direction.max}}, {"gravity", {c.gravity.x, c.gravity.y}}, {"drag", c.drag},
      {"size", {c.size.min, c.size.max}}, {"end_size", c.end_size}, {"rotation", {c.rotation.min, c.rotation.max}},
      {"angular_velocity", {c.angular_velocity.min, c.angular_velocity.max}},
      {"color", {c.color.r, c.color.g, c.color.b, c.color.a}},
      {"end_color", {c.end_color.r, c.end_color.g, c.end_color.b, c.end_color.a}}};
    // Optional operations are written only when used, so recipes without them keep their exact text.
    if(c.velocity_x.min != 0 || c.velocity_x.max != 0 || c.velocity_y.min != 0 || c.velocity_y.max != 0) {
      json["velocity_x"] = {c.velocity_x.min, c.velocity_x.max};
      json["velocity_y"] = {c.velocity_y.min, c.velocity_y.max};
    }
    if(c.color_stop_count) {
      auto &stops = json["color_stops"] = nlohmann::json::array();
      for(uint32_t i = 0; i < c.color_stop_count; ++i) {
        const auto &stop = c.color_stops[i];
        stops.push_back({{"at", stop.at}, {"color", {stop.color.r, stop.color.g, stop.color.b, stop.color.a}}});
      }
    }
    if(c.wind.period_ms || c.wind.amplitude.x != 0 || c.wind.amplitude.y != 0)
      json["wind"] = {{"amplitude", {c.wind.amplitude.x, c.wind.amplitude.y}}, {"period_ms", c.wind.period_ms}, {"phase_ms", c.wind.phase_ms}};
    if(c.ground.enabled) {
      auto &ground = json["ground"] = {{"y", c.ground.y}, {"restitution", {c.ground.restitution.min, c.ground.restitution.max}},
        {"slide", c.ground.slide}, {"splash", {c.ground.splash.min, c.ground.splash.max}}};
      if(c.ground.block_count) {
        auto &blocks = ground["blocks"] = nlohmann::json::array();
        for(uint32_t i = 0; i < c.ground.block_count; ++i)
          blocks.push_back({{"x", {c.ground.blocks[i].left, c.ground.blocks[i].right}}, {"top", c.ground.blocks[i].top}});
      }
    }
    return json;
  }
}
