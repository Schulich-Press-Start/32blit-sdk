#include "builtin_defaults.hpp"
#include "input_bindings.hpp"

#include <cstdio>
#include <string>

namespace {
#ifdef BLIT_REGISTRY_KEEP_3D
  // The registry being replaced. A component name in quotes only appears there as a key.
  std::string previous;

  void read_previous(const char *path) {
    auto *in = std::fopen(path, "rb");
    if(!in) return;
    char buffer[4096];
    for(std::size_t count; (count = std::fread(buffer, 1, sizeof(buffer), in)) > 0;) previous.append(buffer, count);
    std::fclose(in);
  }

  // A game without 3D lists the SDK's 3D components only when its registry already did, so a build never takes away
  // components that the project's scenes use.
  bool listed(const sdk::ComponentInfo &info) {
    const std::string name = info.name;
    if(!info.builtin || name.size() < 2 || name.compare(name.size() - 2, 2, "3D") != 0) return true;
    return previous.find('"' + name + '"') != std::string::npos;
  }
#else
  void read_previous(const char *) {}
  bool listed(const sdk::ComponentInfo &) { return true; }
#endif
  void write_json_string(std::FILE *out, const char *text) {
    std::fputc('"', out);
    for(auto p = reinterpret_cast<const unsigned char *>(text); *p; ++p) {
      if(*p == '"' || *p == '\\') std::fputc('\\', out);
      if(*p < 0x20) std::fprintf(out, "\\u%04x", static_cast<unsigned>(*p));
      else std::fputc(*p, out);
    }
    std::fputc('"', out);
  }
}

int main(int argc, char **argv) {
  if(argc != 2 && argc != 3) return 1;
  if(argc == 3) read_previous(argv[2]);
  if(const char *duplicate = sdk::duplicate_component_name()) {
    std::fprintf(stderr, "Two components are named %s; remove the game's own copy (Door is built in).\n", duplicate);
    return 1;
  }
  auto *out = std::fopen(argv[1], "wb");
  if(!out) {
    std::perror(argv[1]);
    return 1;
  }
  std::fputs("{\"version\":1,\"components\":{", out);
  const char *component_separator = "";
  for(uint16_t i = 0; i < sdk::component_count(); ++i) {
    const auto &info = *sdk::component_by_id(i);
    if(!listed(info)) continue;
    // SDK_COMPONENT stringifies C++ identifiers; they cannot contain quotes or backslashes.
    std::fprintf(out, "%s\"%s\":{", component_separator, info.name);
    component_separator = ",";
    for(uint8_t j = 0; j < info.field_count; ++j) {
      const auto &field = info.fields[j];
      std::fprintf(out, "%s\"%s\":\"%s\"", j ? "," : "", field.name, sdk::field_type_name(field.type));
    }
    std::fputc('}', out);
  }
  // Optional scene-text values. Reflection alone can't construct custom components.
  std::fputs("},\"defaults\":{", out);
  component_separator = "";
  for(uint16_t i = 0; i < sdk::component_count(); ++i) {
    const auto &info = *sdk::component_by_id(i);
    if(!listed(info)) continue;
    const auto *defaults = static_cast<const char *>(sdk::builtin_component_defaults(info));
    if(!defaults) continue;
    std::fprintf(out, "%s\"%s\":{", component_separator, info.name);
    component_separator = ",";
    const char *field_separator = "";
    for(uint8_t j = 0; j < info.field_count; ++j) {
      const auto &field = info.fields[j];
      char value[sdk::max_value_text];
      if(sdk::format_value(field.type, defaults + field.offset, value, sizeof(value)) < 0) continue;
      std::fprintf(out, "%s\"%s\":", field_separator, field.name);
      write_json_string(out, value);
      field_separator = ",";
    }
    std::fputc('}', out);
  }
  std::fputs("},\"choices\":{", out);
  component_separator = "";
  for(uint16_t i = 0; i < sdk::component_count(); ++i) {
    const auto &info = *sdk::component_by_id(i);
    if(!listed(info)) continue;
    bool opened = false;
    for(uint8_t j = 0; j < info.field_count; ++j) {
      const auto &field = info.fields[j];
      if(!field.choice_count) continue;
      if(!opened) {
        std::fprintf(out, "%s\"%s\":{", component_separator, info.name);
        component_separator = ",";
      }
      std::fprintf(out, "%s\"%s\":[", opened ? "," : "", field.name);
      opened = true;
      for(uint8_t k = 0; k < field.choice_count; ++k) {
        std::fprintf(out, "%s{\"value\":%u,\"name\":", k ? "," : "", static_cast<unsigned>(field.choices[k].value));
        write_json_string(out, field.choices[k].name);
        std::fputc('}', out);
      }
      std::fputc(']', out);
    }
    if(opened) std::fputc('}', out);
  }
  // Actions declared with SDK_INPUT_ACTIONS, in declaration order, with their fallback button names.
  std::fputs("},\"actions\":[", out);
  for(std::size_t i = 0; i < sdk::declared_input_action_count(); ++i) {
    const auto &action = *sdk::declared_input_action(i);
    std::fputs(i ? ",{\"name\":" : "{\"name\":", out);
    write_json_string(out, action.name);
    std::fputs(",\"fallback\":", out);
    if(const char *fallback = sdk::button_name(action.fallback)) write_json_string(out, fallback);
    else std::fputs("null", out);
    std::fputc('}', out);
  }
  std::fputs("]}\n", out);
  const bool failed = std::ferror(out) != 0;
  return std::fclose(out) != 0 || failed;
}
