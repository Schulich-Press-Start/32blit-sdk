#include "reprojection_3d_environment.hpp"
#include "engine/engine.hpp"

#include <cerrno>
#include <cstdlib>
#include <cstring>

namespace sdk {
BLIT3D_VARIANT_BEGIN
namespace {
  // Frames SPS_REPROJ_TRACE keeps when the settings asked for none: about 18 minutes at 60 Hz.
  constexpr uint32_t environment_trace_frames = 65536;

  const char *variable(const char *name) {
    const char *text = std::getenv(name);
    return text && *text ? text : nullptr;
  }

  bool invalid(const char *name, const char *expected) {
    blit::log(blit::LogLevel::Warning, "%s must be %s; ignored", name, expected);
    return false;
  }

  bool read_switch(const char *name, bool &value) {
    const char *text = variable(name);
    if(!text) return true;
    if(!std::strcmp(text, "0") || !std::strcmp(text, "1")) {
      value = *text == '1';
      return true;
    }
    return invalid(name, "0 or 1");
  }

  bool read_integer(const char *name, long minimum, long maximum, long &value) {
    const char *text = variable(name);
    if(!text) return true;
    char *end = nullptr;
    errno = 0;
    const long parsed = std::strtol(text, &end, 10);
    if(errno || *end || parsed < minimum || parsed > maximum) return invalid(name, "a whole number in range");
    value = parsed;
    return true;
  }

  bool read_int(const char *name, long minimum, long maximum, int &value) {
    long parsed = value;
    if(!read_integer(name, minimum, maximum, parsed)) return false;
    value = int(parsed);
    return true;
  }

  bool read_float(const char *name, float &value) {
    const char *text = variable(name);
    if(!text) return true;
    char *end = nullptr;
    const float parsed = std::strtof(text, &end);
    if(*end || !(parsed >= 0)) return invalid(name, "a non-negative number");
    value = parsed;
    return true;
  }

  bool read_mode(ReprojectionMode3D &mode) {
    const char *text = variable("SPS_REPROJ");
    if(!text) return true;
    if(!std::strcmp(text, "0") || !std::strcmp(text, "off")) mode = ReprojectionMode3D::Off;
    else if(!std::strcmp(text, "1") || !std::strcmp(text, "always")) mode = ReprojectionMode3D::Always;
    else if(!std::strcmp(text, "adaptive")) mode = ReprojectionMode3D::Adaptive;
    else if(!std::strcmp(text, "overlap")) mode = ReprojectionMode3D::Overlap;
    else return invalid("SPS_REPROJ", "off, adaptive, always or overlap (0 or 1)");
    return true;
  }
}

bool reprojection_settings_from_environment(ReprojectionSettings3D &settings, const char **trace_path) {
  // Largest CPU index Linux affinity masks address.
  constexpr long max_cpu = 1023;
  // Real-time priorities and nice values Linux accepts.
  constexpr long max_fifo = 99, min_nice = -20, max_nice = 19;
  constexpr long max_dwell_ms = 60000, max_lead_ms = 200;
  bool ok = read_mode(settings.mode);
  ok = read_float("SPS_REPROJ_ON_MS", settings.adaptive_on_ms) && ok;
  ok = read_float("SPS_REPROJ_OFF_MS", settings.adaptive_off_ms) && ok;
  long dwell = long(settings.adaptive_dwell_ms);
  if(read_integer("SPS_REPROJ_DWELL_MS", 0, max_dwell_ms, dwell)) settings.adaptive_dwell_ms = uint32_t(dwell);
  else ok = false;
  ok = read_float("SPS_REPROJ_EST_SCALE", settings.adaptive_estimate_scale) && ok;
  long lead = long(settings.lead_ms);
  if(read_integer("SPS_REPROJ_LEAD_MS", 0, max_lead_ms, lead)) settings.lead_ms = float(lead);
  else ok = false;
  ok = read_switch("SPS_REPROJ_OVERLAY", settings.overlays) && ok;
  ok = read_switch("SPS_REPROJ_FILL", settings.fill) && ok;
  ok = read_switch("SPS_REPROJ_BLOCK", settings.block_splat) && ok;
  long fill_span = settings.max_fill_span_px;
  if(read_integer("SPS_REPROJ_MAX_FILL_PX", 0, 65535, fill_span)) settings.max_fill_span_px = uint16_t(fill_span);
  else ok = false;
  float missing = settings.max_missing_fraction;
  if(!read_float("SPS_REPROJ_MAX_MISSING_FRACTION", missing)) ok = false;
  else if(missing <= 1.0f) settings.max_missing_fraction = missing;
  else {
    invalid("SPS_REPROJ_MAX_MISSING_FRACTION", "a fraction from 0 to 1");
    ok = false;
  }
  ok = read_switch("SPS_REPROJ_VERBOSE", settings.log_switches) && ok;
  ok = read_int("SPS_REPROJ_MAIN_CPU", -1, max_cpu, settings.main_cpu) && ok;
  ok = read_int("SPS_REPROJ_RENDER_CPU", -1, max_cpu, settings.render_cpu) && ok;
  ok = read_int("SPS_REPROJ_MAIN_FIFO", 0, max_fifo, settings.main_fifo_priority) && ok;
  ok = read_int("SPS_REPROJ_RENDER_NICE", min_nice, max_nice, settings.render_nice) && ok;
  const char *trace = variable("SPS_REPROJ_TRACE");
  if(trace && !settings.trace_frames) settings.trace_frames = environment_trace_frames;
  if(trace_path) *trace_path = trace;
  return ok;
}
BLIT3D_VARIANT_END
}
