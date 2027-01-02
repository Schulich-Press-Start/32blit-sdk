#pragma once

#include "effect_fields.hpp"
#include "engine/particle.hpp"

namespace sdk::detail {
  inline blit::ParticleConfig read_particle_config(const nlohmann::json &json) {
    if(!json.is_object()) throw std::runtime_error("Expected a particle configuration object.");
    const EffectFields fields(json, "particles");
    fields.only({"capacity", "burst", "duration_ms", "shape", "radius", "half_extents", "rate", "lifetime_ms", "speed", "direction",
                 "velocity_x", "velocity_y", "gravity", "drag", "size", "end_size", "rotation", "angular_velocity", "color", "end_color",
                 "color_stops", "wind", "ground"});
    blit::ParticleConfig c;
    fields.integer("capacity", c.capacity); fields.integer("burst", c.burst); fields.integer("duration_ms", c.duration_ms);
    if(const auto it = json.find("shape"); it != json.end()) {
      if(*it == "point") c.shape = blit::ParticleShape::Point;
      else if(*it == "circle") c.shape = blit::ParticleShape::Circle;
      else if(*it == "rectangle") c.shape = blit::ParticleShape::Rectangle;
      else throw std::runtime_error("Particle shape must be point, circle, or rectangle.");
    }
    fields.number("radius", c.radius); fields.number("rate", c.rate); fields.number("drag", c.drag); fields.number("end_size", c.end_size);
    fields.numbers("half_extents", {&c.half_extents.x, &c.half_extents.y});
    fields.numbers("gravity", {&c.gravity.x, &c.gravity.y});
    fields.range("lifetime_ms", c.lifetime_ms);
    fields.range("speed", c.speed); fields.range("direction", c.direction);
    fields.range("velocity_x", c.velocity_x); fields.range("velocity_y", c.velocity_y);
    fields.range("size", c.size); fields.range("rotation", c.rotation);
    fields.range("angular_velocity", c.angular_velocity);
    fields.color("color", c.color); fields.color("end_color", c.end_color);
    fields.color_stops(c.color_stops, c.color_stop_count);
    if(fields.has("wind")) {
      const auto wind = fields.object("wind");
      wind.only({"amplitude", "period_ms", "phase_ms"});
      wind.numbers("amplitude", {&c.wind.amplitude.x, &c.wind.amplitude.y});
      wind.integer("period_ms", c.wind.period_ms);
      wind.integer("phase_ms", c.wind.phase_ms);
    }
    if(fields.has("ground")) {
      const auto ground = fields.object("ground");
      ground.only({"y", "restitution", "slide", "splash", "blocks"});
      c.ground.enabled = true;
      ground.number("y", c.ground.y);
      ground.range("restitution", c.ground.restitution);
      ground.number("slide", c.ground.slide);
      ground.range("splash", c.ground.splash);
      ground.list("blocks", 4, [&](const EffectFields &entry) {
        entry.only({"x", "top"});
        if(!entry.has("x") || !entry.has("top")) throw std::runtime_error("Each particles.ground.blocks entry needs 'x' and 'top'.");
        auto &block = c.ground.blocks[c.ground.block_count++];
        entry.numbers("x", {&block.left, &block.right});
        entry.number("top", block.top);
      });
    }
    if(!blit::valid_particle_config(c)) throw std::runtime_error("Particle configuration exceeds its finite range or pool/lifetime limits.");
    return c;
  }

  inline nlohmann::json write_particle_config(const blit::ParticleConfig &c) {
    if(!blit::valid_particle_config(c)) throw std::runtime_error("Invalid particle configuration.");
    nlohmann::json json = {{"capacity", c.capacity}, {"burst", c.burst}, {"duration_ms", c.duration_ms},
      {"shape", c.shape == blit::ParticleShape::Point ? "point" : c.shape == blit::ParticleShape::Circle ? "circle" : "rectangle"},
      {"radius", c.radius}, {"half_extents", {c.half_extents.x, c.half_extents.y}}, {"rate", c.rate},
      {"lifetime_ms", effect_range_json(c.lifetime_ms)}, {"speed", effect_range_json(c.speed)},
      {"direction", effect_range_json(c.direction)}, {"gravity", {c.gravity.x, c.gravity.y}}, {"drag", c.drag},
      {"size", effect_range_json(c.size)}, {"end_size", c.end_size}, {"rotation", effect_range_json(c.rotation)},
      {"angular_velocity", effect_range_json(c.angular_velocity)},
      {"color", effect_color_json(c.color)}, {"end_color", effect_color_json(c.end_color)}};
    // Optional operations are written only when used, so recipes without them keep their exact text.
    if(c.velocity_x.min != 0 || c.velocity_x.max != 0 || c.velocity_y.min != 0 || c.velocity_y.max != 0) {
      json["velocity_x"] = effect_range_json(c.velocity_x);
      json["velocity_y"] = effect_range_json(c.velocity_y);
    }
    if(c.color_stop_count) json["color_stops"] = effect_stops_json(c.color_stops, c.color_stop_count);
    if(c.wind.period_ms || c.wind.amplitude.x != 0 || c.wind.amplitude.y != 0)
      json["wind"] = {{"amplitude", {c.wind.amplitude.x, c.wind.amplitude.y}}, {"period_ms", c.wind.period_ms}, {"phase_ms", c.wind.phase_ms}};
    if(c.ground.enabled) {
      auto &ground = json["ground"] = {{"y", c.ground.y}, {"restitution", effect_range_json(c.ground.restitution)},
        {"slide", c.ground.slide}, {"splash", effect_range_json(c.ground.splash)}};
      if(c.ground.block_count) {
        auto &blocks = ground["blocks"] = nlohmann::json::array();
        for(uint32_t i = 0; i < c.ground.block_count; ++i)
          blocks.push_back({{"x", {c.ground.blocks[i].left, c.ground.blocks[i].right}}, {"top", c.ground.blocks[i].top}});
      }
    }
    return json;
  }
}
