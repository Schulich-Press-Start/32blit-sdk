#include "module_test_api.hpp"

#include "engine/api_private.hpp"

namespace module_test {
  std::string save_path;
  int log_count = 0;
  std::string last_log;

  void reset_log() {
    log_count = 0;
    last_log.clear();
  }

  namespace {
    uint32_t now() { return 1000; }
    uint32_t random() { return 1; }
    uint32_t us_timer() { return 1000000; }
    uint32_t max_us_timer() { return UINT32_MAX; }
    const char *get_save_path() { return save_path.c_str(); }
    void debug(const char *line) {
      ++log_count;
      last_log = line;
    }

    blit::APIConst make_api() {
      blit::APIConst api{};
      api.now = now;
      api.random = random;
      api.get_us_timer = us_timer;
      api.get_max_us_timer = max_us_timer;
      api.get_save_path = get_save_path;
      api.debug = debug;
      return api;
    }

    const blit::APIConst test_api = make_api();
    blit::APIData test_api_data;
  }
}

namespace blit {
  const APIConst &api = module_test::test_api;
  APIData &api_data = module_test::test_api_data;
}
