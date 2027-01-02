// The debug bridge's hit command, from the socket to the falling body. Only builds with the bridge have it, so this
// program compiles the bridge and GameScene3D itself with BLIT_DEV_BRIDGE.
#include "game_scene.hpp"
#include "../../tests/support/check.hpp"
#include "../../tests/support/api_stub.hpp"
#include "bridge.hpp"
#include "scene_3d_game.hpp"
#include "project_assets.hpp"
#include "engine/api_private.hpp"
#include "engine/update_hooks.hpp"
#include "audio/audio.hpp"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace {
  uint32_t clock_time = 1000;
  uint32_t milliseconds() { return clock_time; }
  uint32_t microseconds() { return clock_time * 1000; }
  uint32_t maximum_timer() { return UINT32_MAX; }
  uint32_t random_value() { return 7; }
  void debug_line(const char *text) { std::fprintf(stderr, "%s\n", text); }
  blit::AudioChannel audio_channels[CHANNEL_COUNT];
  const blit::APIConst graphics_api = [] {
    blit::APIConst result{};
    result.version_major = blit::api_version_major;
    result.version_minor = blit::api_version_minor;
    result.channels = audio_channels;
    result.now = milliseconds; result.random = random_value; result.debug = debug_line;
    result.get_us_timer = microseconds; result.get_max_us_timer = maximum_timer;
    return result;
  }();
}
BLIT_TEST_API(graphics_api)

namespace {
  // Hips, chest and head above each other, with one corner of a quad on each end. The guard is turned a quarter to
  // the left, twice as large and moved, so mixing up its own space and the world cannot pass.
  struct Project {
    std::filesystem::path previous = std::filesystem::current_path(), root;
    Project() {
      root = std::filesystem::temp_directory_path() /
        ("blit-bridge-hit-" + std::to_string(std::chrono::high_resolution_clock::now().time_since_epoch().count()));
      CHECK(std::filesystem::create_directories(root / "assets"));
      put("assets/red.material.json", R"({"version":1,"color":[255,0,0]})");
      put("assets/man.mesh.json", R"({"version":1,"vertices":[[-0.3,0,0,0,0,1,0,0],[0.3,0,0,0,0,1,0,0],[0.3,1,0,0,0,1,0,0],[-0.3,1,0,0,0,1,0,0]],)"
        R"("skin":[[0,255,0,0],[0,255,0,0],[2,255,2,0],[1,255,1,0]],"primitives":[{"indices":[0,1,2,0,2,3]}]})");
      put("assets/man.skel.json", R"({"version":1,"bones":[{"name":"hips"},{"name":"chest","parent":0,"rest":[0,0.5,0,0,0,0,1,1,1,1]},)"
        R"({"name":"head","parent":1,"rest":[0,0.4,0,0,0,0,1,1,1,1]}]})");
      put("assets/man.anim3d.json", R"({"version":1,"clips":[{"name":"stand","tracks":[{"bone":1,"keys":[[0,0,0.5,0,0,0,0,1,1,1,1]]}]}]})");
      const std::string man = "  MeshRenderer3D mesh=assets/man.mesh.json material=assets/red.material.json lighting=0 double_sided=true\n"
        "  Animator3D skeleton=assets/man.skel.json animations=assets/man.anim3d.json clip=stand\n  Ragdoll3D impulse_radius=1.5\n";
      put("room.scene", "scene 1 Room\nentity camera\n  Transform3D x=9 y=1 rotation_y=0.70710678 rotation_w=0.70710678\n  Camera3D far_plane=30\n"
        "entity floor\n  Transform3D y=-0.5\n  Collider3D size_x=20 size_y=1 size_z=20\n"
        "entity other\n  Transform3D z=-5 y=0.1\n" + man +
        "entity guard\n  Transform3D x=3 y=0.1 rotation_y=0.70710678 rotation_w=0.70710678 scale_x=2 scale_y=2 scale_z=2\n" + man);
      put("blit-project.json", R"({"scene":"room.scene"})");
      std::filesystem::current_path(root);
      clock_time = 1000;
      blit::detail::reset_fixed_update_clock();
    }
    ~Project() {
      std::filesystem::current_path(previous);
      std::error_code error;
      std::filesystem::remove_all(root, error);
    }
    void put(const char *path, const std::string &text) {
      std::ofstream output(root / path, std::ios::binary);
      output << text;
      output.close();
      CHECK(bool(output));
    }
  };

  struct Game {
    Project project;
    sdk::GameScene game{16};
    std::unique_ptr<sdk::GameScene3D> view = std::make_unique<sdk::GameScene3D>(game);
    Game() { CHECK(game.open()); }
    sdk::Entity guard() { return game.world.find("guard"); }
    sdk::RagdollState3D state(const char *name) { return view->scene().ragdoll_state(game.world.find(name)); }
    void run(int steps) {
      for(int i = 0; i < steps; ++i) { clock_time += 10; view->update(clock_time - 10); }
    }
    std::vector<uint16_t> picture() {
      const blit::Size size(sdk::Renderer3D::screen_width(), sdk::Renderer3D::screen_height());
      std::vector<uint16_t> pixels(size_t(size.w) * size.h);
      blit::Surface surface(reinterpret_cast<uint8_t *>(pixels.data()), blit::PixelFormat::RGB565, size);
      sdk::Error3D error;
      CHECK(view->render(surface, error));
      return pixels;
    }
  };

  // The editor's side of the connection.
  struct Client {
#ifdef _WIN32
    SOCKET socket;
    void close() { closesocket(socket); }
#else
    int socket;
    void close() { ::close(socket); }
#endif
    explicit Client(Game &game) {
      int port = 47310;
      for(;; ++port) {
        CHECK(port < 47400);
        if(sdk::dev_bridge::start(("127.0.0.1:" + std::to_string(port)).c_str(), nullptr)) {
          sdk::bridge_attach(game.game.world, game.game.scene_runtime());
          if(sdk::dev_bridge::after_init() && sdk::dev_bridge::enabled()) break;
        }
        sdk::dev_bridge::stop();
      }
      socket = ::socket(AF_INET, SOCK_STREAM, 0);
      sockaddr_in address{};
      address.sin_family = AF_INET;
      address.sin_port = htons(uint16_t(port));
      inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);
      CHECK(connect(socket, reinterpret_cast<const sockaddr *>(&address), sizeof(address)) == 0);
    }
    ~Client() {
      close();
      sdk::dev_bridge::stop();
    }
    std::string send(const std::string &command) {
      const std::string line = "{\"id\":1,\"console\":\"" + command + "\"}\n";
      CHECK(::send(socket, line.data(), int(line.size()), 0) == int(line.size()));
      // The bridge answers from poll(), so this thread waits for the reply on another one.
      std::string reply;
      std::atomic<bool> done{false};
      std::thread reader([&] {
        for(char byte; recv(socket, &byte, 1, 0) == 1 && byte != '\n';) reply += byte;
        done = true;
      });
      const auto give_up = std::chrono::steady_clock::now() + std::chrono::seconds(10);
      while(!done && std::chrono::steady_clock::now() < give_up) {
        uint32_t buttons = 0;
        sdk::dev_bridge::poll({"Hit", 160, 120, 0, 0, 0}, buttons);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
      }
      CHECK(done);
      reader.join();
      return reply;
    }
    bool accepts(const std::string &command) { return send(command).find("\"ok\":true") != std::string::npos; }
    bool refuses(const std::string &command, const char *reason) {
      const auto reply = send(command);
      if(reply.find("\"ok\":false") != std::string::npos && reply.find(reason) != std::string::npos) return true;
      std::fprintf(stderr, "%s -> %s\n", command.c_str(), reply.c_str());
      return false;
    }
  };

  size_t different(const std::vector<uint16_t> &a, const std::vector<uint16_t> &b) {
    size_t count = 0;
    for(size_t i = 0; i < a.size(); ++i) count += a[i] != b[i];
    return count;
  }

  std::vector<uint16_t> fall_from_code(sdk::Vec3D impulse) {
    Game game;
    sdk::Ragdoll3DHit hit;
    hit.impulse = impulse;
    hit.impulse_point = {3, 1.1f, 0};
    CHECK(game.view->scene().start_ragdoll(game.guard(), hit));
    game.run(25);
    return game.picture();
  }

  void a_hit_pushes_the_named_character_where_and_how_it_says() {
    std::vector<uint16_t> fallen;
    {
      Game game;
      Client client(game);
      CHECK(client.accepts("hit guard 0 0.5 0 1 0 0 4"));
      CHECK(game.state("guard") == sdk::RagdollState3D::Moving && game.state("other") == sdk::RagdollState3D::None);
      game.run(25);
      fallen = game.picture();
    }
    // The guard's own +x is the world's -z, which the camera sees as a fall to one side.
    const auto same = different(fallen, fall_from_code({0, 0, -4})), opposite = different(fallen, fall_from_code({0, 0, 4}));
    std::printf("Pixels apart: %zu the same way, %zu the other way\n", same, opposite);
    CHECK(same < 20 && opposite > 200);
  }

  void standing_up_brings_the_character_back_and_it_can_be_hit_again() {
    Game game;
    Client client(game);
    game.run(1);
    const auto standing = game.picture();
    CHECK(client.accepts("hit guard 0 0.5 0 1 0 0 4"));
    game.run(25);
    CHECK(game.picture() != standing);
    // A second hit does not need to wait for the first.
    CHECK(client.accepts("hit guard 0 0.5 0 1 0 0 4") && game.state("guard") == sdk::RagdollState3D::Moving);
    CHECK(client.accepts("set guard.Ragdoll3D.limp false"));
    game.run(1);
    CHECK(game.state("guard") == sdk::RagdollState3D::None && game.picture() == standing);
  }

  void a_wrong_hit_is_refused_with_its_reason_and_changes_nothing() {
    Game game;
    Client client(game);
    CHECK(client.refuses("hit ghost 0 0 0 1 0 0 4", "no entity 'ghost'"));
    CHECK(client.refuses("hit floor 0 0 0 1 0 0 4", "'floor' has no Animator3D"));
    CHECK(client.refuses("hit " + std::string(200, 'x') + " 0 0 0 1 0 0 4", "entity name too long"));
    CHECK(client.refuses("hit guard 0 0 0 1 0 0", "expected hit"));
    CHECK(client.refuses("hit guard 0 0 0 1 0 0 4 5", "expected hit"));
    CHECK(client.refuses("hit guard 0 0 0 1 0 0 nan", "finite"));
    CHECK(client.refuses("hit guard inf 0 0 1 0 0 4", "finite"));
    CHECK(client.refuses("hit guard 0 0 0 0 0 0 4", "must not be zero"));
    CHECK(game.state("guard") == sdk::RagdollState3D::None);
    CHECK(client.accepts("destroy other"));
    CHECK(client.refuses("hit other 0 0 0 1 0 0 4", "no entity 'other'"));
    // Every other command still reaches the bridge.
    CHECK(client.refuses("hitt guard", "expected set"));
    CHECK(client.accepts("set guard.Ragdoll3D.gravity 5"));
  }

  void only_the_latest_view_answers_and_only_it_can_leave() {
    Game game;
    Client client(game);
    {
      sdk::GameScene elsewhere(16);
      auto second = std::make_unique<sdk::GameScene3D>(elsewhere);
      // The newer view answers, and its world has no guard.
      CHECK(client.refuses("hit guard 0 0.5 0 1 0 0 4", "no entity"));
      game.view.reset();
      CHECK(client.refuses("hit guard 0 0.5 0 1 0 0 4", "no entity"));
    }
    CHECK(client.refuses("hit guard 0 0.5 0 1 0 0 4", "expected set"));
  }
}

int main() {
  a_hit_pushes_the_named_character_where_and_how_it_says();
  standing_up_brings_the_character_back_and_it_can_be_hit_again();
  a_wrong_hit_is_refused_with_its_reason_and_changes_nothing();
  only_the_latest_view_answers_and_only_it_can_leave();
  std::puts("PASSED: hits from the editor");
}
