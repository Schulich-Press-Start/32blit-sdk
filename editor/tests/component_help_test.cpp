#include "../component_help.hpp"
#include "registry.hpp"
#include "check.hpp"

#include <cstdio>

namespace {
  // A new SDK component or field fails here until component_help.cpp describes it, so none reaches the inspector
  // without an explanation.
  void every_sdk_component_and_field_is_explained() {
    int missing = 0;
    for(uint16_t id = 0; id < sdk::component_count(); ++id) {
      const auto &type = *sdk::component_by_id(id);
      if(!type.builtin) continue;
      if(!editor::component_help(type.name)) {
        std::fprintf(stderr, "editor/component_help.cpp: add a description of %s\n", type.name);
        ++missing;
      }
      for(uint8_t i = 0; i < type.field_count; ++i) {
        if(editor::field_help(type.name, type.fields[i].name)) continue;
        std::fprintf(stderr, "editor/component_help.cpp: add a description of %s.%s\n", type.name, type.fields[i].name);
        ++missing;
      }
    }
    CHECK(missing == 0);
  }

  void a_games_own_component_gets_no_sdk_description() {
    CHECK(!editor::component_help("Health"));
    // Also a field name the SDK's components share.
    CHECK(!editor::field_help("Health", "width"));
  }
}

int main() {
  every_sdk_component_and_field_is_explained();
  a_games_own_component_gets_no_sdk_description();
  std::puts("Component help tests passed");
  return EXIT_SUCCESS;
}
