#define SDL_MAIN_HANDLED
#include "../tile_preview.hpp"
#include <backends/imgui_impl_sdlrenderer2.h>
#include <chrono>
#include <fstream>
#include <cstdio>
#include <cstdlib>
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#include <stb_image.h>

namespace {
[[noreturn]] void fail(const char *expression,int line) {std::fprintf(stderr,"tile_preview_test.cpp:%d: %s (%s)\n",line,expression,SDL_GetError());std::exit(EXIT_FAILURE);}
#define CHECK(x) do {if(!(x)) fail(#x,__LINE__);} while(false)
struct TemporaryProject {
  std::filesystem::path root;
  TemporaryProject() {
    root=std::filesystem::temp_directory_path()/("blit-editor-pixels-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    CHECK(std::filesystem::create_directory(root));
    // Original two-pixel RGBA fixture: red, blue. No third-party artwork.
    const uint8_t png[]{137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,2,0,0,0,1,8,6,0,0,0,244,34,127,138,0,0,0,14,73,68,65,84,120,156,99,248,207,192,0,66,255,1,15,249,3,253,133,17,153,118,0,0,0,0,73,69,78,68,174,66,96,130};
    std::ofstream image(root/"original.png",std::ios::binary);image.write(reinterpret_cast<const char *>(png),sizeof(png));image.close();CHECK(image.good());
    const auto descriptor=nlohmann::json::parse(R"({"tile_width":1,"tile_height":1,"pages":[{"image":"original.png","width":2,"height":1}],"tile_art":{"1":{"page":0,"source":[0,0,1,1]},"2":{"page":0,"source":[1,0,1,1]}},"animations":[{"name":"pulse","cell":1,"frames":[{"cell":1,"duration_ms":1000},{"cell":2,"duration_ms":1000}]}]})");
    std::ofstream json(root/"original.tileset.json");json<<descriptor.dump();json.close();CHECK(json.good());
    blit::Map map({0,0,1,1});CHECK(map.set_cell_size({1,1}));map.tilesets.push_back({1,2,"original.tileset.json",{}});map.add_layer("Ground",{1});
    const auto bytes=blit::write_map(map);CHECK(!bytes.empty());
    std::ofstream binary(root/"main.map",std::ios::binary);binary.write(reinterpret_cast<const char *>(bytes.data()),std::streamsize(bytes.size()));binary.close();CHECK(binary.good());
  }
  ~TemporaryProject() {std::error_code error;std::filesystem::remove_all(root,error);}
};
}
int main() {
  SDL_SetMainReady();SDL_SetHint(SDL_HINT_VIDEODRIVER,"dummy");CHECK(SDL_Init(SDL_INIT_VIDEO)==0);
  auto *surface=SDL_CreateRGBSurfaceWithFormat(0,32,32,32,SDL_PIXELFORMAT_RGBA32);CHECK(surface);
  auto *renderer=SDL_CreateSoftwareRenderer(surface);CHECK(renderer);
  ImGui::CreateContext();auto &io=ImGui::GetIO();io.IniFilename=nullptr;io.DisplaySize={32,32};io.DeltaTime=1.f/60;
  CHECK(ImGui_ImplSDLRenderer2_Init(renderer));
  {
    TemporaryProject project;editor::TilePreview preview;preview.load(renderer,project.root,"main.map");CHECK(preview.error().empty());CHECK(preview.map());
    const auto render=[&](uint32_t time,uint64_t revision,bool expect_recompose,uint8_t red,uint8_t blue) {
      preview.finish_frame();ImGui_ImplSDLRenderer2_NewFrame();ImGui::NewFrame();
      const bool changed=preview.begin_composite(renderer,{16,16},{0,0,1,1},16,revision,IM_COL32(0,0,0,255),time);CHECK(changed==expect_recompose);
      if(changed) preview.composite_layer(0,time);
      preview.finish_composite(*ImGui::GetForegroundDrawList(),{0,0},{16,16});
      ImGui::Render();SDL_SetRenderDrawColor(renderer,0,0,0,255);CHECK(SDL_RenderClear(renderer)==0);
      ImGui_ImplSDLRenderer2_RenderDrawData(ImGui::GetDrawData(),renderer);SDL_RenderPresent(renderer);
      uint8_t pixels[32*32*4];CHECK(SDL_RenderReadPixels(renderer,nullptr,SDL_PIXELFORMAT_RGBA32,pixels,32*4)==0);
      const auto *pixel=pixels+(8*32+8)*4;CHECK(pixel[0]==red && pixel[1]==0 && pixel[2]==blue && pixel[3]==255);
    };
    render(0,1,true,255,0);render(500,1,false,255,0);render(1000,1,true,0,255);
    CHECK(preview.map()->set_tile("Ground",{0,0},0));render(1000,2,true,0,0);
    CHECK(preview.map()->set_tile("Ground",{0,0},1));render(0,3,true,255,0);
    CHECK(preview.map()->set_tile("Ground",{0,0},2));
    auto *authored=preview.map();authored->layers.at("Ground").blend_mode="unsupported-editor-test-mode";
    preview.load(renderer,project.root,"main.map");CHECK(!preview.error().empty());CHECK(preview.map()==authored);
    render(0,4,true,0,255); // Failed resource preparation must keep the previous surfaces alive.
    authored->layers.at("Ground").blend_mode="normal";
    preview.load(renderer,project.root,"main.map");CHECK(preview.error().empty());CHECK(preview.map()==authored);
    render(0,5,true,0,255); // A successful refresh must not replace unsaved painted cells.
  }
  ImGui_ImplSDLRenderer2_Shutdown();ImGui::DestroyContext();SDL_DestroyRenderer(renderer);SDL_FreeSurface(surface);SDL_Quit();
  std::puts("SDL native map pixels / animation frame cache / repaint tests passed");
  return 0;
}
