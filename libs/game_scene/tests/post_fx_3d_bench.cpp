#include "post_fx_3d.hpp"
#include "screen_layers_3d.hpp"
#include "graphics/surface.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <vector>

int main() {
  constexpr int width=320,height=240;
  std::vector<uint16_t> source(width*height), frame(source.size());
  for(int y=0;y<height;++y) for(int x=0;x<width;++x) {
    const bool highlight=((x/32+y/32)&3)==0;
    source[size_t(y)*width+x]=highlight?0xffff:uint16_t(((x&15)<<11)|((y&31)<<5)|((x+y)&15));
  }
  blit::Surface surface(reinterpret_cast<uint8_t *>(frame.data()),blit::PixelFormat::RGB565,{width,height});
  sdk::detail::PostFx3DPass pass;
  pass.prepare(width,height);
  // Its second render thread draws half of the picture in the rows marked "both lanes".
  sdk::Config3D config;
  config.max_meshes=config.max_textures=config.max_instances=1;
  sdk::Error3D error;
  const auto renderer=sdk::Renderer3D::create(config,error);
  if(!renderer) return 1;
  sdk::PostFx3D fx;
  // The sun near a corner, so every ghost is on the picture.
  sdk::detail::ScreenLayers3D layers;
  layers.camera.position={0,0,5};
  layers.sky.enabled=true;layers.sky.lens_flare=1;layers.sky.sun={-.45f,.3f,-1};
  layers.sun_visible=1;
  // The flare is placed on the compiled render frame, so its row needs a 320x240 build.
  const int modes=sdk::Renderer3D::render_width()==width && sdk::Renderer3D::render_height()==height ? 5 : 4;
  for(int row=0;row<modes*sdk::Renderer3D::lanes();++row) {
    const int mode=row%modes;
    auto *const lanes=row<modes?nullptr:renderer.get();
    if(lanes&&mode==0) continue;
    fx.enabled=mode>=1 && mode<=3;
    fx.exposure=mode==3?1.f:.85f;fx.tint_b=mode==3?255:220;
    fx.bloom_enabled=mode==2 || mode==3;
    fx.vignette=mode==3?.5f:0.f;
    // Take CPU time across a batch on Linux, where the handheld's wall clock can be coarse.
    // The MSVC clock is wall time. Both include the same framebuffer reset in every mode.
    constexpr int frames_per_batch=64;
    std::array<double,20> samples{},walls{};
    uint32_t checksum=0;
    for(size_t batch=0;batch<samples.size();++batch) {
      const auto wall_begin=std::chrono::steady_clock::now();
      const auto begin=std::clock();
      for(int i=0;i<frames_per_batch;++i) {
        std::copy(source.begin(),source.end(),frame.begin());
        if(!pass.apply(surface,fx,lanes)) return 1;
        if(mode==4) sdk::detail::draw_lens_flare3d(surface,layers,lanes);
      }
      const auto end=std::clock();
      if(begin==std::clock_t(-1) || end==std::clock_t(-1)) return 1;
      samples[batch]=double(end-begin)*1e6/(double(CLOCKS_PER_SEC)*frames_per_batch);
      walls[batch]=std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-wall_begin).count()/frames_per_batch;
      for(const auto pixel:frame) checksum=checksum*31u+pixel;
    }
    std::sort(samples.begin(),samples.end());std::sort(walls.begin(),walls.end());
    const char *names[]={"off","grading","bloom+grading","bloom+vignette","lens flare"};
#ifdef _MSC_VER
    constexpr const char *clock_name="wall";
#else
    constexpr const char *clock_name="CPU";
#endif
    std::printf("%s 320x240 %s %s incl reset p50_us=%.2f p95_us=%.2f elapsed_p50_us=%.2f elapsed_p95_us=%.2f checksum=%08x\n",
                names[mode],lanes?"both lanes":"one lane",clock_name,(samples[9]+samples[10])*.5,samples[18],
                (walls[9]+walls[10])*.5,walls[18],unsigned(checksum));
  }
}
