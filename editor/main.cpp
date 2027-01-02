#ifdef __EMSCRIPTEN__
#include "web_project.hpp"
#include <emscripten.h>
#else
#include "three_d_variant.hpp"
#endif
#include "appearance.hpp"
#include "editor_app.hpp"
#include "frame_pacing.hpp"

#include <SDL.h>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <SDL_syswm.h>
#include <dwmapi.h>
#endif
#include <imgui.h>
#include <imgui_internal.h>
#include <backends/imgui_impl_sdl2.h>
#include <backends/imgui_impl_sdlrenderer2.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace editor {
  namespace {
    namespace fs = std::filesystem;

#if defined(_WIN32) || defined(__EMSCRIPTEN__)
    /// @brief Replaces the UI font with one rasterized for the current display, uploaded on the next frame.
    /// @param file TrueType file, or empty for ImGui's built-in font.
    /// @param pixels Font size in pixels.
    /// @param density Rasterizer density for high-DPI canvases.
    void rebuild_fonts(const std::string &file, float pixels, float density) {
      auto &io = ImGui::GetIO();
      ImGui_ImplSDLRenderer2_DestroyFontsTexture();
      io.FontDefault = nullptr;
      io.Fonts->Clear();
      ImFontConfig config;
      config.SizePixels = pixels;
      config.RasterizerDensity = density;
      if(file.empty() || !io.Fonts->AddFontFromFileTTF(file.c_str(), pixels, &config)) io.Fonts->AddFontDefault(&config);
    }

#endif

#ifdef _WIN32
    // Windows 11 rounds top-level window corners by default; the editor's panels run to the frame edge, so ask DWM
    // for square corners. Older Windows ignores the attribute.
    void square_window_corners(SDL_Window *window) {
      SDL_SysWMinfo info{};
      SDL_VERSION(&info.version);
      if(!SDL_GetWindowWMInfo(window, &info) || info.subsystem != SDL_SYSWM_WINDOWS) return;
      const DWM_WINDOW_CORNER_PREFERENCE corners = DWMWCP_DONOTROUND;
      DwmSetWindowAttribute(info.info.win.window, DWMWA_WINDOW_CORNER_PREFERENCE, &corners, sizeof(corners));
    }

    class EditorDpi {
    public:
      EditorDpi(SDL_Window *window, const Appearance &appearance) : appearance_(appearance) {
        SDL_SysWMinfo info{};
        SDL_VERSION(&info.version);
        if(SDL_GetWindowWMInfo(window, &info) && info.subsystem == SDL_SYSWM_WINDOWS)
          window_ = info.info.win.window;
        if(const char *windows = SDL_getenv("WINDIR")) {
          const auto font = std::filesystem::u8path(windows) / "Fonts" / "segoeui.ttf";
          std::error_code error;
          if(std::filesystem::is_regular_file(font, error)) font_ = font.u8string();
        }
        refresh();
      }

      void refresh() {
        const unsigned dpi = window_ ? GetDpiForWindow(window_) : 96;
        if(!dpi || dpi == dpi_) return;
        dpi_ = dpi;
        const float scale = dpi / 96.0f;
        appearance_.apply_scale(scale);
        // Re-rasterize at the new size, rather than stretching an old atlas.
        rebuild_fonts(font_, 16.0f * scale, 1.0f);
      }

      /// @brief Forces refresh() to rebuild the fonts, which a lost device needs once their build data is freed.
      void reset() { dpi_ = 0; }

      /// @brief Frees the font file and atlas pixels once the backend has uploaded the atlas texture.
      void release_build_data() {
        auto &fonts = *ImGui::GetIO().Fonts;
        if(!fonts.TexPixelsAlpha8 && !fonts.TexPixelsRGBA32) return;
        fonts.ClearTexData();
        fonts.ClearInputData();
      }

    private:
      const Appearance &appearance_;
      std::string font_;
      HWND window_ = nullptr;
      unsigned dpi_ = 0;
    };
#endif

    bool process_editor_event(Editor &editor, const SDL_Event &event) {
      if(editor.capture_input(event)) return true;
      const bool input = ImGui_ImplSDL2_ProcessEvent(&event);
      if(event.type == SDL_RENDER_DEVICE_RESET) {
        ImGui_ImplSDLRenderer2_DestroyFontsTexture();
        editor.invalidate_maps(true);
      }
      return input;
    }

    bool render_frame(SDL_Renderer *renderer, Editor &editor, Appearance &appearance) {
      #ifndef __EMSCRIPTEN__
      static const bool profiling = SDL_getenv("BLIT_EDITOR_PROFILE") != nullptr;
      const auto started = profiling ? SDL_GetPerformanceCounter() : 0;
      #endif
      ImGui_ImplSDLRenderer2_NewFrame();
      ImGui_ImplSDL2_NewFrame();
      ImGui::NewFrame();
      const bool running = editor.draw(appearance);
      ImGui::Render();
      #ifndef __EMSCRIPTEN__
      const auto built = profiling ? SDL_GetPerformanceCounter() : 0;
      #endif

      auto *data = ImGui::GetDrawData();
      SDL_RenderSetScale(renderer, data->FramebufferScale.x, data->FramebufferScale.y);
      SDL_SetRenderDrawColor(renderer, 25, 25, 25, 255);
      SDL_RenderClear(renderer);
      ImGui_ImplSDLRenderer2_RenderDrawData(data, renderer);
      #ifndef __EMSCRIPTEN__
      const auto drawn = profiling ? SDL_GetPerformanceCounter() : 0;
      #endif
      SDL_RenderPresent(renderer);
      #ifndef __EMSCRIPTEN__
      if(profiling) {
        const auto finished = SDL_GetPerformanceCounter();
        static const auto frequency = SDL_GetPerformanceFrequency();
        struct Samples { Uint64 start=0; double build=0,draw=0,present=0,raster=0,upload=0; unsigned frames=0,passes=0; };
        static Samples samples;
        if(!samples.start) samples.start = started;
        const auto timing = editor.frame_timing();
        samples.build += double(built-started)*1000000/frequency;
        samples.draw += double(drawn-built)*1000000/frequency;
        samples.present += double(finished-drawn)*1000000/frequency;
        samples.raster += timing.raster_us; samples.upload += timing.upload_us;
        ++samples.frames; samples.passes += timing.passes;
        if(finished-samples.start >= frequency) {
          SDL_RendererInfo info{}; SDL_GetRendererInfo(renderer,&info);
          const double count = samples.frames;
          std::fprintf(stderr,"EDITOR_PROFILE backend=%s fps=%.1f ui_ms=%.3f raster_ms=%.3f upload_ms=%.3f draw_ms=%.3f present_ms=%.3f passes=%u\n",
            info.name?info.name:"unknown",count*frequency/double(finished-samples.start),
            (samples.build-samples.raster-samples.upload)/(1000*count),samples.raster/(1000*count),samples.upload/(1000*count),
            samples.draw/(1000*count),samples.present/(1000*count),samples.passes);
          samples = {}; samples.start = finished;
        }
      }
      #endif
      return running;
    }

#ifdef __EMSCRIPTEN__
    class BrowserEditor {
    public:
      BrowserEditor(SDL_Window *window, SDL_Renderer *renderer)
        : window_(window), renderer_(renderer), editor_(std::make_unique<Editor>(nullptr, nullptr, renderer)) {}

      void import_project() {
        replace_project(unpack_web_project);
      }

      void create_project(const char *name) {
        replace_project([name](const fs::path &staging) { return create_web_project(staging, name ? name : ""); });
      }

      void export_project() {
        if(editor_->project_root().empty()) throw std::runtime_error("Create or import a project first.");
        if(editor_->has_unsaved_files()) throw std::runtime_error("Use File > Save All or discard unsaved edits before exporting.");
        pack_web_project(editor_->project_root());
      }

      void resize(int width, int height) {
        int old_width = 0, old_height = 0;
        SDL_GetWindowSize(window_, &old_width, &old_height);
        if(width != old_width || height != old_height) SDL_SetWindowSize(window_, width, height);
      }

      void frame() {
        SDL_Event event;
        while(SDL_PollEvent(&event)) process_editor_event(*editor_, event);
        int width = 0, height = 0, pixels = 0, pixel_height = 0;
        SDL_GetWindowSize(window_, &width, &height);
        if(width > 0 && SDL_GetRendererOutputSize(renderer_, &pixels, &pixel_height) == 0) {
          // Quantize to avoid rebuilding the font when a one-pixel rounding difference changes the ratio.
          const float density = std::max(1.0f, std::round(16.0f * pixels / width) / 16.0f);
          if(density != font_density_) {
            font_density_ = density;
            rebuild_fonts({}, 16.0f, density);
          }
        }
        render_frame(renderer_, *editor_, appearance_);
      }

    private:
      template<class Prepare> void replace_project(Prepare prepare) {
        const auto next = 1 - slot_;
        const auto staging = slot_path(next);
        fs::remove_all(staging);
        try {
          const auto root = prepare(staging);
          // Keep the current project until staging and editor initialization succeed.
          editor_ = std::make_unique<Editor>(nullptr, root.c_str(), renderer_);
          if(GImGui->OpenPopupStack.Size) ImGui::ClosePopupToLevel(0, false);
        } catch(...) {
          std::error_code error;
          fs::remove_all(staging, error);
          throw;
        }
        std::error_code error;
        fs::remove_all(slot_path(slot_), error);
        slot_ = next;
      }

      static const char *slot_path(int slot) { return slot == 0 ? "/editor-project-a" : "/editor-project-b"; }
      SDL_Window *window_;
      SDL_Renderer *renderer_;
      Appearance appearance_;
      std::unique_ptr<Editor> editor_;
      int slot_ = 0;
      float font_density_ = 0;
    };

    std::unique_ptr<BrowserEditor> browser_editor;

    template<class Action, class... Args>
    const char *browser_project_action(Action action, Args... args) {
      static std::string error;
      try {
        if(!browser_editor) throw std::runtime_error("Editor has not started.");
        (browser_editor.get()->*action)(args...);
        return "";
      } catch(const std::exception &e) {
        error = e.what();
        return error.c_str();
      }
    }

    int event_loop(SDL_Window *window, SDL_Renderer *renderer, const char *, const char *, sdk::RenderProfile3D) {
      browser_editor = std::make_unique<BrowserEditor>(window, renderer);
      EM_ASM({ Module['editorReady'](); });
      // Simulate an infinite loop so run() does not destroy its SDL/ImGui state.
      emscripten_set_main_loop_arg([](void *state) { static_cast<BrowserEditor *>(state)->frame(); }, browser_editor.get(), 0, true);
      return 0;
    }
#else
    /// @brief Reports whether the user is holding or dragging something, so every frame counts.
    /// @return True while a mouse button or key is down, a control other than a text box is active, or ImGui still has
    ///   events that it spreads over several frames.
    bool interacting() {
      const auto &g = *GImGui;
      if(g.InputEventsQueue.Size || (g.ActiveId && g.ActiveId != g.InputTextState.ID)) return true;
      // Named keys include the mouse buttons.
      for(int key = ImGuiKey_NamedKey_BEGIN; key < ImGuiKey_NamedKey_END; ++key)
        if(ImGui::IsKeyDown(ImGuiKey(key))) return true;
      return false;
    }

    /// @brief Requests the frame that next shows or hides the text cursor; a focused text box needs no other frames.
    void request_cursor_blink() {
      const auto &g = *GImGui;
      if(!g.ActiveId || g.ActiveId != g.InputTextState.ID || !g.IO.ConfigInputTextCursorBlink) return;
      // ImGui shows the cursor for the first 0.8 s of every 1.2 s, counting up from a negative time after typing.
      constexpr float visible = 0.8f, period = 1.2f;
      const float time = g.InputTextState.CursorAnim, phase = time > 0 ? std::fmod(time, period) : time;
      request_frame(1000.0 * ((phase <= visible ? visible : period) - phase));
    }

    int event_loop(SDL_Window *window, SDL_Renderer *renderer, const char *address, const char *project,
                   sdk::RenderProfile3D viewport_size) {
      Appearance appearance;
#ifdef _WIN32
      square_window_corners(window);
      EditorDpi dpi(window, appearance);
#endif
      auto editor = std::make_unique<Editor>(address, project, renderer, viewport_size);
#ifdef _WIN32
      const std::unique_ptr<char, decltype(&SDL_free)> base(SDL_GetBasePath(), SDL_free);
      auto executable_dir = base ? fs::u8path(base.get()) : fs::path{};
      if(!executable_dir.has_filename()) executable_dir = executable_dir.parent_path();
      auto sdk_dir = executable_dir.empty() ? fs::path{} : executable_dir.parent_path() / "32blit-sdk";
      if(const auto *configured = SDL_getenv("32BLIT_DIR"); configured && *configured) {
        sdk_dir = fs::u8path(configured);
      } else {
        if((sdk_dir.empty() || !fs::is_regular_file(sdk_dir / "32blit-config.cmake")) && *BLIT_EDITOR_SOURCE_SDK)
          sdk_dir = fs::u8path(BLIT_EDITOR_SOURCE_SDK);
        if(fs::is_regular_file(sdk_dir / "32blit-config.cmake"))
          // inherited by CMake; a project's cache still wins
          SetEnvironmentVariableW(L"32BLIT_DIR", sdk_dir.c_str());
      }
#endif
      // The loop sleeps until an event, a wake_editor() call or a requested frame; see FramePacer.
      FramePacer pacer;
      bool focused = (SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS) != 0;
      // Chooses the project to open once the current one may close; empty while the editor itself is to close.
      std::function<fs::path()> next_project;
      const auto request_leave = [&](std::function<fs::path()> next) {
        next_project = std::move(next);
        editor->request_leave();
        if(!editor->asking_to_leave()) return;
        // The question must be seen, also when the window was closed from the taskbar.
        if(SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) SDL_RestoreWindow(window);
        SDL_RaiseWindow(window);
      };
      for(;;) {
        const auto frame_start = SDL_GetTicks64();
        FramePacer::State state;
        state.visible = !(SDL_GetWindowFlags(window) & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN));
        state.focused = focused;
        state.interacting = interacting();
        state.polling = editor->needs_poll();
        const int wait = pacer.wait_ms(frame_clock_ms(), state);
        SDL_Event event;
        bool repaint = false, user_input = false;
        for(bool pending = wait ? SDL_WaitEventTimeout(&event, wait) : SDL_PollEvent(&event);
            pending; pending = SDL_PollEvent(&event)) {
          if(event.type == SDL_QUIT || (event.type == SDL_WINDOWEVENT && event.window.event == SDL_WINDOWEVENT_CLOSE)) {
            request_leave({});
            repaint = true;
            continue;
          }
          const bool input = process_editor_event(*editor, event);
#ifdef _WIN32
          if(event.type == SDL_RENDER_DEVICE_RESET) dpi.reset();
#endif
          repaint |= input || event.type == SDL_RENDER_TARGETS_RESET || event.type == SDL_RENDER_DEVICE_RESET;
          user_input |= input && (event.type != SDL_WINDOWEVENT || event.window.event != SDL_WINDOWEVENT_EXPOSED);
          if(event.type == SDL_WINDOWEVENT && event.window.event == SDL_WINDOWEVENT_FOCUS_GAINED) focused = true;
          if(event.type == SDL_WINDOWEVENT && event.window.event == SDL_WINDOWEVENT_FOCUS_LOST) focused = false;
        }
        // A wake_editor() call only ends the wait; tick() finds what arrived and whether it shows.
        repaint |= editor->tick();
        if(!next_project && editor->take_leave()) return 0;
        if(SDL_GetWindowFlags(window) & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN)) continue;
        if(!repaint && !pacer.frame_due(frame_clock_ms(), state)) continue;
#ifdef _WIN32
        dpi.refresh();
#endif
        pacer.begin_frame();
        if(!render_frame(renderer, *editor, appearance)) request_leave({});
        request_cursor_blink();
        pacer.end_frame(frame_clock_ms(), user_input, repaint);
#ifdef _WIN32
        dpi.release_build_data();
#endif
#ifdef _WIN32
        const auto report = [&](const std::exception &error) {
          SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Could not open project", error.what(), window);
        };
        if(auto creation = editor->take_new_project_request()) {
          request_leave([&, creation = std::move(*creation)] {
            return create_native_project(creation.folder.parent_path(), creation.folder.filename().u8string(), executable_dir, sdk_dir, creation.three_d);
          });
        } else if(editor->take_open_project_request()) {
          SDL_SysWMinfo info{};
          SDL_VERSION(&info.version);
          try {
            auto folder = pick_project_folder(SDL_GetWindowWMInfo(window, &info) ? info.info.win.window : nullptr, false);
            if(!folder.empty()) request_leave([folder = std::move(folder)] { return folder; });
          } catch(const std::exception &error) { report(error); }
          pacer.end_frame(frame_clock_ms(), true, true);
        }
        if(next_project && editor->take_leave()) {
          try {
            const auto folder = std::exchange(next_project, {})();
            editor = std::make_unique<Editor>(address, folder.u8string().c_str(), renderer, editor->viewport_size());
          } catch(const std::exception &error) { report(error); }
          pacer.end_frame(frame_clock_ms(), true, true);
        }
#endif
        // Present returns at once, so the loop keeps the display's rate itself. (SDL's software renderer claims vsync but
        // does not wait either.) While the user holds or drags something, an 8 ms floor, about 120 frames a second,
        // shows the newest input sooner.
        constexpr Uint64 shortest = 8;
        SDL_DisplayMode mode{};
        const bool known = SDL_GetCurrentDisplayMode(SDL_GetWindowDisplayIndex(window), &mode) == 0 && mode.refresh_rate > 0;
        const Uint64 interval = interacting() ? shortest : std::max<Uint64>(shortest, 1000 / (known ? mode.refresh_rate : 60));
        const auto elapsed = SDL_GetTicks64() - frame_start;
        if(elapsed < interval) SDL_Delay(static_cast<Uint32>(interval - elapsed));
      }
    }
#endif

    int run(const char *address, const char *project, sdk::RenderProfile3D viewport_size) {
      SDL_SetMainReady();
#ifdef _WIN32
      SDL_SetHint(SDL_HINT_WINDOWS_DPI_AWARENESS, "permonitorv2");
#elif defined(__EMSCRIPTEN__)
      SDL_SetHint(SDL_HINT_EMSCRIPTEN_KEYBOARD_ELEMENT, "#canvas");
#endif
      if(SDL_Init(SDL_INIT_VIDEO) != 0) {
        std::fprintf(stderr, "Could not initialize SDL: %s\n", SDL_GetError());
        return 1;
      }
      struct QuitSDL { ~QuitSDL() { SDL_Quit(); } } quit;
      std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)> window(
        SDL_CreateWindow("32blit editor", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 1120, 740,
                         SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI), SDL_DestroyWindow);
      if(!window) {
        std::fprintf(stderr, "Could not create editor window: %s\n", SDL_GetError());
        return 1;
      }
#ifdef _WIN32
      SDL_SysWMinfo info{};
      SDL_VERSION(&info.version);
      if(SDL_GetWindowWMInfo(window.get(), &info) && info.subsystem == SDL_SYSWM_WINDOWS) {
        const auto icon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(101));
        if(icon) {
          SendMessageW(info.info.win.window, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(icon));
          SendMessageW(info.info.win.window, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(icon));
        }
        const unsigned dpi = GetDpiForWindow(info.info.win.window);
        const float scale = dpi ? dpi / 96.0f : 1.0f;
        int width = static_cast<int>(std::lround(1120.0f * scale));
        int height = static_cast<int>(std::lround(740.0f * scale));
        SDL_Rect usable{};
        if(SDL_GetDisplayUsableBounds(SDL_GetWindowDisplayIndex(window.get()), &usable) == 0 && usable.w > 0 && usable.h > 0) {
          width = std::min(width, static_cast<int>(usable.w * 0.92f));
          height = std::min(height, static_cast<int>(usable.h * 0.92f));
        }
        SDL_SetWindowSize(window.get(), std::max(600, width), std::max(400, height));
        SDL_SetWindowPosition(window.get(), SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
      }
#endif
#ifndef __EMSCRIPTEN__
      SDL_SetWindowMinimumSize(window.get(), 600, 400);
#endif
#ifdef _WIN32
      // SDL's default Direct3D 9 costs about 20 MB, and a driver hint turns batching off; SDL_RENDER_DRIVER still overrides.
      SDL_SetHint(SDL_HINT_RENDER_DRIVER, "direct3d11");
      SDL_SetHint(SDL_HINT_RENDER_BATCHING, "1");
#endif
      std::unique_ptr<SDL_Renderer, decltype(&SDL_DestroyRenderer)> renderer(
        SDL_CreateRenderer(window.get(), -1, SDL_RENDERER_ACCELERATED), SDL_DestroyRenderer);
      if(!renderer) renderer.reset(SDL_CreateRenderer(window.get(), -1, SDL_RENDERER_SOFTWARE));
      if(!renderer) {
        std::fprintf(stderr, "Could not create SDL renderer: %s\n", SDL_GetError());
        return 1;
      }
#ifndef __EMSCRIPTEN__
      // SDL's software renderer draws the editor UI roughly ten times slower than Direct3D/OpenGL.
      if(SDL_RendererInfo info{}; SDL_GetRendererInfo(renderer.get(), &info) == 0 && (info.flags & SDL_RENDERER_SOFTWARE)) {
        const auto *forced = SDL_getenv("SDL_RENDER_DRIVER");
        const std::string reason = forced && *forced ? "SDL_RENDER_DRIVER=" + std::string(forced) : "no accelerated renderer";
        std::fprintf(stderr, "Editor is using SDL's slow software renderer (%s).\n", reason.c_str());
        SDL_SetWindowTitle(window.get(), (std::string(SDL_GetWindowTitle(window.get())) + " - software rendering, slow (" + reason + ")").c_str());
      }
#endif

      IMGUI_CHECKVERSION();
      ImGui::CreateContext();
      ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
      ImGui::GetIO().IniFilename = nullptr;
      const bool platform = ImGui_ImplSDL2_InitForSDLRenderer(window.get(), renderer.get());
      const bool graphics = platform && ImGui_ImplSDLRenderer2_Init(renderer.get());
      int result = 1;
      if(graphics) {
        result = event_loop(window.get(), renderer.get(), address, project, viewport_size);
        ImGui_ImplSDLRenderer2_Shutdown();
      } else {
        std::fprintf(stderr, "Could not initialize the ImGui SDL2 backends\n");
      }
      if(platform) ImGui_ImplSDL2_Shutdown();
      ImGui::DestroyContext();
      return result;
    }
  }
}

#ifdef __EMSCRIPTEN__
extern "C" EMSCRIPTEN_KEEPALIVE const char *web_create_project(const char *name) {
  return editor::browser_project_action(&editor::BrowserEditor::create_project, name);
}

extern "C" EMSCRIPTEN_KEEPALIVE const char *web_import_project() {
  return editor::browser_project_action(&editor::BrowserEditor::import_project);
}

extern "C" EMSCRIPTEN_KEEPALIVE const char *web_export_project() {
  return editor::browser_project_action(&editor::BrowserEditor::export_project);
}

extern "C" EMSCRIPTEN_KEEPALIVE void web_resize_canvas(int width, int height) {
  if(editor::browser_editor) editor::browser_editor->resize(width, height);
}

int main() {
  try { return editor::run(nullptr, nullptr, {}); }
  catch(const std::exception &error) { std::fprintf(stderr, "%s\n", error.what()); return 1; }
}
#else
int main(int argc, char **argv) {
  const char *address = nullptr, *project = nullptr;
  sdk::RenderProfile3D viewport_size{};
  bool viewport_chosen = false;
  constexpr auto usage =
    "Usage: 32blit-editor [--project <directory>] [--connect 127.0.0.1:<port>] [--viewport-res <WxH>|auto]\n"
    "  --viewport-res  3D viewport resolution: 160x120, 320x240, 480x272, 640x480, or auto (the project's 3D Resolution)";
  for(int i = 1; i < argc; ++i) {
    const std::string_view flag = argv[i];
    if(flag == "--help") { std::puts(usage); return 0; }
    if(i + 1 == argc) { std::puts(usage); return 2; }
    if(flag == "--project" && !project) project = argv[++i];
    else if(flag == "--connect" && !address && editor::bridge_port(argv[i + 1])) address = argv[++i];
    else if(flag == "--viewport-res" && !viewport_chosen && editor::parse_preview_size3d(argv[i + 1], viewport_size)) {
      viewport_chosen = true;
      ++i;
    }
    else { std::puts(usage); return 2; }
  }
  try { return editor::run(address, project, viewport_size); }
  catch(const std::exception &error) { std::fprintf(stderr, "%s\n", error.what()); return 1; }
}
#endif
