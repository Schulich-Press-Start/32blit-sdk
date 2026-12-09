#pragma once

#include "engine/particle.hpp"
#include <nlohmann/json.hpp>
#include <cmath>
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
    const auto integer = [&](const char *key, uint32_t &out) {
      const auto it = json.find(key);
      if(it == json.end()) return;
      if(!it->is_number_integer() || it->get<double>() < 0 || it->get<double>() > UINT32_MAX)
        throw std::runtime_error(std::string("Expected nonnegative integer for particles.") + key + ".");
      out = it->get<uint32_t>();
    };
    const auto number = [&](const char *key, float &out) {
      if(const auto it = json.find(key); it != json.end()) out = scalar(*it, key);
    };
    const auto pair = [&](const char *key, float &a, float &b) {
      if(const auto it = json.find(key); it != json.end()) {
        if(!it->is_array() || it->size() != 2) throw std::runtime_error(std::string("Expected two numbers for particles.") + key + ".");
        a = scalar((*it)[0], key); b = scalar((*it)[1], key);
      }
    };
    const auto color = [&](const char *key, blit::ParticleColor &out) {
      if(const auto it = json.find(key); it != json.end()) {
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
    // Reject misspelled operations instead of silently publishing an inert authoring control.
    for(auto it = json.begin(); it != json.end(); ++it) {
      const auto &k = it.key();
      if(k != "capacity" && k != "burst" && k != "duration_ms" && k != "shape" && k != "radius" &&
         k != "half_extents" && k != "rate" && k != "lifetime_ms" && k != "speed" && k != "direction" &&
         k != "gravity" && k != "drag" && k != "size" && k != "end_size" && k != "rotation" &&
         k != "angular_velocity" && k != "color" && k != "end_color")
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
    pair("size", c.size.min, c.size.max); pair("rotation", c.rotation.min, c.rotation.max);
    pair("angular_velocity", c.angular_velocity.min, c.angular_velocity.max);
    color("color", c.color); color("end_color", c.end_color);
    if(!blit::valid_particle_config(c)) throw std::runtime_error("Particle configuration exceeds its finite range or pool/lifetime limits.");
    return c;
  }

  inline nlohmann::json write_particle_config(const blit::ParticleConfig &c) {
    if(!blit::valid_particle_config(c)) throw std::runtime_error("Invalid particle configuration.");
    return {{"capacity", c.capacity}, {"burst", c.burst}, {"duration_ms", c.duration_ms},
      {"shape", c.shape == blit::ParticleShape::Point ? "point" : c.shape == blit::ParticleShape::Circle ? "circle" : "rectangle"},
      {"radius", c.radius}, {"half_extents", {c.half_extents.x, c.half_extents.y}}, {"rate", c.rate},
      {"lifetime_ms", {c.lifetime_ms.min, c.lifetime_ms.max}}, {"speed", {c.speed.min, c.speed.max}},
      {"direction", {c.direction.min, c.direction.max}}, {"gravity", {c.gravity.x, c.gravity.y}}, {"drag", c.drag},
      {"size", {c.size.min, c.size.max}}, {"end_size", c.end_size}, {"rotation", {c.rotation.min, c.rotation.max}},
      {"angular_velocity", {c.angular_velocity.min, c.angular_velocity.max}},
      {"color", {c.color.r, c.color.g, c.color.b, c.color.a}},
      {"end_color", {c.end_color.r, c.end_color.g, c.end_color.b, c.end_color.a}}};
  }
}
