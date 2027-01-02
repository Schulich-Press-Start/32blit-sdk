#if defined(_WIN32) && !defined(WIN32)
#define WIN32
#endif

#ifdef __EMSCRIPTEN__
#include <emscripten/emscripten.h>
#endif

#include "SDL.h"
#include <algorithm>
#include <cstdlib>
#include <cstdio>
#include <iostream>

#ifndef __EMSCRIPTEN__
#include <charconv>
#include <string_view>
#endif

#include "Input.hpp"
#include "Multiplayer.hpp"
#ifndef __EMSCRIPTEN__
#include "Panel.hpp"
#endif
#include "System.hpp"
#include "Renderer.hpp"
#include "Audio.hpp"
#include "UserCode.hpp"

#include "contrib.hpp"

#ifdef BLIT_DEV_BRIDGE
#include "bridge.hpp"
static int bridge_exit_status = 0;
#endif

#ifdef VIDEO_CAPTURE
#include "VideoCapture.hpp"
#endif

static bool running = true;

SDL_Window* window = nullptr;

System *blit_system;
Input *blit_input;
Multiplayer *blit_multiplayer;
Renderer *blit_renderer;
Audio *blit_audio;

const char *launch_path = nullptr;

#ifdef VIDEO_CAPTURE
VideoCapture *blit_capture;
unsigned int last_record_startstop = 0;
#endif

void handle_event(SDL_Event &event) {
#ifdef BLIT_DEV_BRIDGE
	if(event.type == System::loop_event && event.user.code == -1) {
		bridge_exit_status = 1;
		running = false;
		return;
	}
#endif
	switch (event.type) {
		case SDL_QUIT:
			running = false;
			break;

		case SDL_WINDOWEVENT:
			if (event.window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
				blit_input->handle_focus_lost();
			}
      #ifndef __EMSCRIPTEN__
      else if(event.window.event == SDL_WINDOWEVENT_FOCUS_GAINED) {
        blit_input->handle_focus_gained();
      }
      else if(event.window.event == SDL_WINDOWEVENT_LEAVE) {
        blit_input->handle_mouse_leave();
      } else if(event.window.event == SDL_WINDOWEVENT_RESIZED ||
                event.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) {
        blit_input->refresh_pointer();
      }
      #endif
#ifdef __EMSCRIPTEN__
			else if (event.window.event == SDL_WINDOWEVENT_RESIZED) {
				blit_renderer->resize(event.window.data1, event.window.data2);
			}
#endif
			break;

		case SDL_MOUSEBUTTONUP:
		case SDL_MOUSEBUTTONDOWN:
			blit_input->handle_mouse(event.button.button, event.type == SDL_MOUSEBUTTONDOWN, event.button.x, event.button.y);
			break;

		case SDL_MOUSEMOTION:
      blit_input->handle_mouse_motion(event.motion.state, event.motion.x, event.motion.y);
			break;

		// fall-though
		case SDL_KEYDOWN:
		case SDL_KEYUP:
			if (!blit_input->handle_keyboard(event.key.keysym, event.type == SDL_KEYDOWN)) {
#ifdef VIDEO_CAPTURE
				switch (event.key.keysym.sym) {
				case SDLK_r:
					if (event.type == SDL_KEYDOWN && SDL_GetTicks() - last_record_startstop > 1000) {
						if (blit_capture->recording()) blit_capture->stop();
						else blit_capture->start();
						last_record_startstop = SDL_GetTicks();
					}
				}
#endif
			}
			break;

		case SDL_CONTROLLERBUTTONDOWN:
		case SDL_CONTROLLERBUTTONUP:
			blit_input->handle_controller_button(event.cbutton.which, event.cbutton.button, event.type == SDL_CONTROLLERBUTTONDOWN);
			break;

		case SDL_CONTROLLERAXISMOTION:
			blit_input->handle_controller_motion(event.caxis.which, event.caxis.axis, event.caxis.value);
			break;

		case SDL_CONTROLLERDEVICEADDED:
      blit_input->handle_controller_added(event.cdevice.which);
			break;

		case SDL_CONTROLLERDEVICEREMOVED:
      blit_input->handle_controller_removed(event.cdevice.which);
			break;

#if SDL_VERSION_ATLEAST(2, 0, 14)
    case SDL_CONTROLLERSENSORUPDATE:
      if(event.csensor.sensor == SDL_SENSOR_ACCEL)
        blit_input->handle_controller_accel(event.csensor.data);
      break;
#endif

		case SDL_RENDER_TARGETS_RESET:
			std::cout << "Targets reset" << std::endl;
			break;

		case SDL_RENDER_DEVICE_RESET:
			std::cout << "Device reset" << std::endl;
#ifndef __EMSCRIPTEN__
			if(!blit_renderer->restore_textures())
				std::cerr << "could not restore the game screen: " << SDL_GetError() << std::endl;
#endif
			break;

		default:
			if(event.type == System::loop_event) {
				blit_renderer->update(blit_system);
        #ifndef __EMSCRIPTEN__
        blit_input->refresh_pointer();
        #endif
				blit_system->notify_redraw();
				blit_renderer->present();
#ifdef VIDEO_CAPTURE
				if (blit_capture->recording()) blit_capture->capture(blit_renderer);
#endif
			} else if (event.type == System::timer_event) {
				switch(event.user.code) {
					case 0:
						SDL_SetWindowTitle(window, metadata_title);
						break;
					case 1:
						SDL_SetWindowTitle(window, (std::string(metadata_title) + " [SLOW]").c_str());
						break;
					case 2:
						SDL_SetWindowTitle(window, (std::string(metadata_title) + " [FROZEN]").c_str());
						break;
				}
			}
			break;
	}
}

#ifdef __EMSCRIPTEN__
void em_loop() {
	SDL_Event event;
	while (SDL_PollEvent(&event)) {
		handle_event(event);
	}

	if(blit_system->loop()) {
		blit_renderer->update(blit_system);
		blit_renderer->present();
	}
}
#endif

#ifndef __EMSCRIPTEN__
static bool parse_panel_size(std::string_view value, char separator) {
  const auto split = value.find(separator);
  if(split == std::string_view::npos)
    return false;

  int width, height;
  const auto middle = value.data() + split;
  const auto end = value.data() + value.size();
  const auto parsed_width = std::from_chars(value.data(), middle, width);
  const auto parsed_height = std::from_chars(middle + 1, end, height);
  if(parsed_width.ec != std::errc{} || parsed_width.ptr != middle ||
     parsed_height.ec != std::errc{} || parsed_height.ptr != end ||
     width < System::lores_width || height < System::lores_height ||
     width > System::max_panel_dimension || height > System::max_panel_dimension)
    return false;

  System::width = width;
  System::height = height;
  return true;
}
#endif

int main(int argc, char *argv[]) {
#if !defined(__EMSCRIPTEN__)
  // Captured editor stdout is a pipe: newline alone does not flush it.
  std::setvbuf(stdout, nullptr, _IONBF, 0);
  const auto game_panel = game_panel_size();
  System::width = std::max<int>(System::width, game_panel.w);
  System::height = std::max<int>(System::height, game_panel.h);
#endif
  int x = SDL_WINDOWPOS_UNDEFINED, y = SDL_WINDOWPOS_UNDEFINED;
  bool fullscreen = false;
  bool show_fps = false;
#ifdef BLIT_DEV_BRIDGE
  const char *bridge_address = nullptr, *restore_path = nullptr;
#endif

  std::cout << metadata_title << " " << metadata_version << std::endl;
  std::cout << "Powered by 32Blit SDL2 runtime - github.com/32blit/32blit-sdk" << std::endl << std::endl;

	auto mp_mode = Multiplayer::Mode::Auto;
	std::string mp_address = "localhost";

	for(int i = 1; i < argc; i++) {
		std::string arg_str(argv[i]);
#ifdef BLIT_DEV_BRIDGE
		if(arg_str == "--bridge" || arg_str == "--restore") {
			if(i + 1 == argc) {
				std::cerr << arg_str << " needs an argument\n";
				return 1;
			}
			(arg_str == "--bridge" ? bridge_address : restore_path) = argv[++i];
			continue;
		}
#endif
#ifdef __EMSCRIPTEN__
		if(arg_str == "--size" && i + 1 < argc) {
			int w, h;
			if(SDL_sscanf(argv[++i], "%d,%d", &w, &h) == 2) {
				if(w * y < System::default_width * System::default_height) {
					System::width = w;
					System::height = h;
				}
			}
			continue;
		}
#else
		if(arg_str == "--panel" || arg_str == "--size") {
			const bool panel_option = arg_str == "--panel";
			if(i + 1 == argc || !parse_panel_size(argv[++i], panel_option ? 'x' : ',')) {
				std::cerr << arg_str << " needs " << (panel_option ? "WxH" : "w,h")
				          << " (panel must fit " << System::lores_width << 'x' << System::lores_height
				          << " lores; maximum " << System::max_panel_dimension << " per side)\n";
				return 1;
			}
			continue;
		}
#endif
		if(arg_str == "--connect" && i + 1 < argc) {
			mp_mode = Multiplayer::Mode::Connect;
			mp_address = std::string(argv[i + 1]);
			i++;
		}
		else if(arg_str == "--launch_path" && i + 1 < argc) {
			launch_path = argv[++i];
		}
		else if(arg_str == "--listen")
			mp_mode = Multiplayer::Mode::Listen;
		else if(arg_str == "--position") {
			SDL_sscanf(argv[i+1], "%d,%d", &x, &y);
		} else if(arg_str == "--fullscreen")
			fullscreen = true;
    else if(arg_str == "--fps")
      show_fps = true;
    else if(arg_str == "--credits") {
			std::cout << "32Blit was made possible by:" << std::endl;
			std::cout << std::endl;
			for(auto name : contributors) {
				if(name != nullptr) {
					std::cout << " * " << name << std::endl;
				}
			}
			std::cout << std::endl;
			std::cout << "Special thanks to:" << std::endl;
			std::cout << std::endl;
			for(auto name : special_thanks) {
				if(name != nullptr) {
					std::cout << " * " << name << std::endl;
				}
			}
			std::cout << std::endl;
			SDL_Quit();
			return 0;
		}
		else if(arg_str == "--info") {
			std::cout << metadata_description << std::endl << std::endl;
			std::cout << " Category: " << metadata_category << std::endl;
			std::cout << " Author:   " << metadata_author << std::endl;
			std::cout << " URL:      " << metadata_url << std::endl << std::endl;
			SDL_Quit();
			return 0;
		}
		else if(arg_str == "--help") {
			std::cout << "Usage: " << argv[0] << " <options>" << std::endl << std::endl;
			std::cout << " --connect <addr>     -- Connect to a listening game instance." << std::endl;
			std::cout << " --listen             -- Listen for incoming connections." << std::endl;
			std::cout << " --position x,y       -- Set window position." << std::endl;
#ifdef __EMSCRIPTEN__
      std::cout << " --size w,h           -- Set display size. (max 320x240)" << std::endl;
#else
			std::cout << " --panel WxH          -- Set the emulated panel size (default 320x240, or the screen of a larger 3D game).\n"
			             " --size w,h           -- Legacy spelling for --panel.\n";
#endif
			std::cout << " --launch_path <file> -- Emulates the file associations on the console." << std::endl;
      std::cout << " --fps                -- Show completed game renders per second (off by default).\n";
#ifdef BLIT_DEV_BRIDGE
			std::cout << " --bridge 127.0.0.1:<port> -- Start the local development bridge.\n"
			             " --restore <file>     -- Restore a snapshot after game init.\n";
#endif
			std::cout << " --credits            -- Print contributor credits and exit." << std::endl;
			std::cout << " --info               -- Print metadata info and exit." << std::endl << std::endl;
			SDL_DestroyWindow(window);
			SDL_Quit();
			return 0;
		}
	}

#ifdef _WIN32
	// Otherwise Windows draws a display-scaled game at 100% and smooth-stretches the
	// window, blurring every pixel. Aware, the panel keeps whole-pixel scaling.
	SDL_SetHint(SDL_HINT_WINDOWS_DPI_AWARENESS, "permonitorv2");
#endif
	if (SDL_Init(SDL_INIT_VIDEO|SDL_INIT_GAMECONTROLLER|SDL_INIT_AUDIO) < 0) {
		std::cerr << "could not initialize SDL2: " << SDL_GetError() << std::endl;
		return 1;
	}

	// Open at twice the panel size in display-scaled units, rounded to a whole
	// multiple of the panel's pixels and kept within the display's usable area.
	int window_scale = 2;
#ifdef _WIN32
	float display_dpi = 0;
	SDL_Rect usable{};
	if(SDL_GetDisplayDPI(0, &display_dpi, nullptr, nullptr) == 0 && display_dpi > 0)
		window_scale = std::max(1, int(2.0f * display_dpi / 96.0f + .5f));
	if(SDL_GetDisplayUsableBounds(0, &usable) == 0)
		while(window_scale > 1 && (System::width * window_scale > usable.w || System::height * window_scale > usable.h))
			--window_scale;
#endif
	Uint32 window_flags = SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI |
	                     (fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
#ifdef __EMSCRIPTEN__
	window_flags |= SDL_WINDOW_OPENGL;
#endif
	window = SDL_CreateWindow(
		metadata_title,
		x, y,
		System::width*window_scale, System::height*window_scale,
		window_flags
	);

	if (window == nullptr) {
		std::cerr << "could not create window: " << SDL_GetError() << std::endl;
		return 1;
	}
	SDL_SetWindowMinimumSize(window, System::width, System::height);

#ifndef __EMSCRIPTEN__
	blit_renderer = new Renderer(window, System::width, System::height);
	if(!blit_renderer->ready()) {
		std::cerr << "could not initialize panel renderer: " << SDL_GetError() << std::endl;
		delete blit_renderer;
		SDL_DestroyWindow(window);
		SDL_Quit();
		return 1;
	}
#endif

#ifdef BLIT_DEV_BRIDGE
	if(!sdk::dev_bridge::start(bridge_address, restore_path)) {
		delete blit_renderer;
		SDL_DestroyWindow(window);
		SDL_Quit();
		return 1;
	}
#endif

  blit_system = new System(show_fps);
	blit_multiplayer = new Multiplayer(mp_mode, mp_address);
#ifdef __EMSCRIPTEN__
	blit_renderer = new Renderer(window, System::width, System::height);
#endif
  blit_input = new Input(blit_system, blit_renderer);
	blit_audio = new Audio();

#ifdef VIDEO_CAPTURE
	blit_capture = new VideoCapture(argv[0]);
#endif

	blit_system->run();

#ifdef __EMSCRIPTEN__
	emscripten_set_main_loop(em_loop, 0, 1);
#else
	SDL_Event event;

	while (running && SDL_WaitEvent(&event)) {
		handle_event(event);
	}
#endif

	if (running) {
		std::cerr << "Main loop exited with error: " << SDL_GetError() << std::endl;
		// ensure timer thread quits
		running = false;
	}

#ifdef VIDEO_CAPTURE
	if (blit_capture->recording()) blit_capture->stop();
	delete blit_capture;
#endif

	// Do not tear down SDL or game globals while frozen user code may still be running.
	if(!blit_system->stop()) std::_Exit(1);
#ifdef BLIT_DEV_BRIDGE
	sdk::dev_bridge::stop();
#endif
	delete blit_audio;
	blit_audio = nullptr;
	delete blit_system;
  delete blit_input;
	delete blit_multiplayer;
	delete blit_renderer;

	SDL_DestroyWindow(window);
	SDL_Quit();
#ifdef BLIT_DEV_BRIDGE
	return bridge_exit_status;
#else
	return 0;
#endif
}
