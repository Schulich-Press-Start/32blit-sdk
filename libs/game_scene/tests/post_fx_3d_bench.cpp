#include "post_fx_3d.hpp"
#include "screen_layers_3d.hpp"
#include "graphics/surface.hpp"

#include <algorithm>
#include <array>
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
  sdk::PostFx3D fx;
  // The sun near a corner, so every ghost is on the picture.
  sdk::detail::ScreenLayers3D layers;
  layers.camera.position={0,0,5};
  layers.sky.enabled=true;layers.sky.lens_flare=1;layers.sky.sun={-.45f,.3f,-1};
  layers.sun_visible=1;
  // The flare is placed on the compiled render frame, so its row needs a 320x240 build.
  const int modes=sdk::Renderer3D::render_width()==width && sdk::Renderer3D::render_height()==height ? 4 : 3;
  for(int mode=0;mode<modes;++mode) {
    fx.enabled=mode==1 || mode==2;
    fx.exposure=.85f;fx.tint_b=220;
    fx.bloom_enabled=mode==2;
    // Take CPU time across a batch on Linux, where the handheld's wall clock can be coarse.
    // The MSVC clock is wall time. Both include the same framebuffer reset in every mode.
    constexpr int frames_per_batch=64;
    std::array<double,20> samples{};
    uint32_t checksum=0;
    for(auto &sample:samples) {
      const auto begin=std::clock();
      for(int i=0;i<frames_per_batch;++i) {
        std::copy(source.begin(),source.end(),frame.begin());
        if(!pass.apply(surface,fx)) return 1;
        if(mode==3) sdk::detail::draw_lens_flare3d(surface,layers);
      }
      const auto end=std::clock();
      if(begin==std::clock_t(-1) || end==std::clock_t(-1)) return 1;
      sample=double(end-begin)*1e6/(double(CLOCKS_PER_SEC)*frames_per_batch);
      for(const auto pixel:frame) checksum=checksum*31u+pixel;
    }
    std::sort(samples.begin(),samples.end());
    const char *names[]={"off","grading","bloom+grading","lens flare"};
#ifdef _MSC_VER
    constexpr const char *clock_name="wall";
#else
    constexpr const char *clock_name="CPU";
#endif
    std::printf("%s 320x240 %s incl reset p50_us=%.2f p95_us=%.2f checksum=%08x\n",names[mode],clock_name,
                (samples[9]+samples[10])*.5,samples[18],unsigned(checksum));
  }
}
