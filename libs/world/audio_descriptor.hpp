#pragma once

#include <set>
#include <stdexcept>
#include <string>

#include <nlohmann/json.hpp>

namespace sdk {
  /// @brief Parse an .audio.json document: an object mapping cue IDs to project-relative WAV paths.
  /// @param input Anything nlohmann::json::parse reads, such as a string or stream.
  /// @return The parsed object.
  /// @throws std::runtime_error for a non-object or a repeated cue ID; parse errors propagate.
  template<typename Input>
  nlohmann::json parse_audio_descriptor(Input &input) {
    using Json = nlohmann::json;
    bool duplicate = false;
    std::set<std::string> ids;
    auto json = Json::parse(input, [&](int depth, Json::parse_event_t event, Json &value) {
      // The DOM alone would silently keep the last value for a repeated key.
      if(depth == 1 && event == Json::parse_event_t::key && !duplicate)
        duplicate = !ids.insert(value.get_ref<const std::string &>()).second;
      return true;
    });
    if(!json.is_object()) throw std::runtime_error("Expected a JSON object mapping cue IDs to WAV paths.");
    if(duplicate) throw std::runtime_error("Audio cue IDs must be unique.");
    return json;
  }

  /// @brief Check one entry of a parsed .audio.json, as it is consumed so errors keep cue order.
  /// @param id The cue ID.
  /// @param value Its value.
  /// @return The WAV path.
  /// @throws std::runtime_error for an empty ID or a value that is not a string.
  inline const std::string &audio_cue_path(const std::string &id, const nlohmann::json &value) {
    if(id.empty()) throw std::runtime_error("Audio cue IDs must not be empty.");
    if(!value.is_string()) throw std::runtime_error("Expected a WAV path for cue '" + id + "'.");
    return value.get_ref<const std::string &>();
  }
}
