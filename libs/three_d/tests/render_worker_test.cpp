#include "detail/render_worker.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

namespace {
using Pixels = std::array<uint16_t, 64 * 64>;
struct Frame { Pixels* pixels; unsigned number; };
void check(bool condition) {
  if (!condition) { std::fputs("render worker frame mismatch\n", stderr); std::exit(1); }
}
uint16_t pixel(unsigned x, unsigned y, unsigned frame) {
  return uint16_t(((x + frame) % 32 << 11) | ((y * 3 + frame) % 64 << 5) | ((x ^ y ^ frame) % 32));
}
void draw(void* context) {
  const auto& frame = *static_cast<Frame*>(context);
  for (unsigned y = 0; y < 64; ++y)
    for (unsigned x = 0; x < 64; ++x)
      (*frame.pixels)[y * 64 + x] = pixel(x, y, frame.number);
}
void expect(const Pixels& pixels, unsigned frame) {
  for (unsigned y = 0; y < 64; ++y)
    for (unsigned x = 0; x < 64; ++x)
      check(pixels[y * 64 + x] == pixel(x, y, frame));
}
struct BandFrame {
  sdk::render_detail::BandWork *work;
  Pixels *pixels;
  std::atomic<unsigned> *hits;
  unsigned bands, number;
};
void draw_band(BandFrame &frame,unsigned band) {
  check(frame.hits[band].fetch_add(1,std::memory_order_relaxed)==0);
  for(unsigned y=band*64/frame.bands;y<(band+1)*64/frame.bands;++y)
    for(unsigned x=0;x<64;++x) (*frame.pixels)[y*64+x]=pixel(x,y,frame.number);
}
void draw_remaining(void *context) {
  auto &frame=*static_cast<BandFrame *>(context);
  for(int band=frame.work->take();band>0;band=frame.work->take()) draw_band(frame,unsigned(band));
}
void shared_band_completion() {
  sdk::render_detail::RenderWorker worker;
  sdk::render_detail::BandWork work;
  std::array<std::atomic<unsigned>,32> hits;
  Pixels pixels;
  check(worker.start());
  for(const unsigned bands:{1u,2u,3u,4u,8u,32u}) {
    for(unsigned number=0;number<40;++number) {
      for(auto &count:hits) count.store(0,std::memory_order_relaxed);
      pixels.fill(0xa55a);
      work.reset(int(bands));
      BandFrame frame{&work,&pixels,hits.data(),bands,number};
      worker.submit(draw_remaining,&frame);
      draw_band(frame,0);
      draw_remaining(&frame);
      worker.wait();
      expect(pixels,number);
      for(unsigned band=0;band<bands;++band) check(hits[band].load(std::memory_order_relaxed)==1);
    }
  }
  worker.stop();
}
void longest_band_first() {
  sdk::render_detail::BandWork work;
  const auto takes=[&](std::initializer_list<int> expected) {
    for(const int band:expected) check(work.take()==band);
    check(work.take()==0&&work.take()==0);
  };
  work.reset(4);takes({3,2,1});
  work.record(1,45);work.record(2,46);work.record(3,27);
  work.reset(4);takes({2,1,3});
  // Times from the last frame stay until a band is drawn again.
  work.record(3,90);
  work.reset(4);takes({3,2,1});
  work.reset(3);takes({2,1});
  work.reset(1);takes({});
}
#ifdef __linux__
void record_cpu(void* context) {
  *static_cast<int*>(context)=sched_getcpu();
}
void affinity_policy() {
  cpu_set_t allowed;
  CPU_ZERO(&allowed);
  check(sched_getaffinity(0,sizeof(allowed),&allowed)==0);
  int cpu=0;
  while(cpu<CPU_SETSIZE&&!CPU_ISSET(cpu,&allowed)) ++cpu;
  check(cpu<CPU_SETSIZE);
  sdk::render_detail::RenderWorker worker;
  check(!worker.start(CPU_SETSIZE));
  check(!worker.start(-2));
  check(worker.start(cpu));
  int actual=-1;
  worker.submit(record_cpu,&actual);
  worker.wait();
  check(actual==cpu);
  worker.stop();
  check(worker.start());
  worker.stop();
}
void record_name(void* context) {
  pthread_getname_np(pthread_self(),static_cast<char*>(context),16);
}
// Reprojection3D finds the lanes by this name, to renice them and no other thread.
void lane_name() {
  sdk::render_detail::RenderWorker worker;
  check(worker.start());
  char name[16]={};
  worker.submit(record_name,name);
  worker.wait();
  check(std::strcmp(name,"blit3d-lane")==0);
  worker.stop();
}
#endif
}
int main() {
  shared_band_completion();
  longest_band_first();
#ifdef __linux__
  affinity_policy();
  lane_name();
#endif
  Pixels pixels{};
  sdk::render_detail::RenderWorker worker;
  // Repeated frames exercise queued/running completion and visibility of writes.
  for (unsigned cycle = 0; cycle < 3; ++cycle) {
    check(worker.start());
    for (unsigned number = 1; number <= 100; ++number) {
      pixels.fill(0xa55a);
      Frame frame{&pixels, number + cycle * 100};
      worker.submit(draw, &frame);
      worker.wait();
      expect(pixels, frame.number);
    }
    worker.stop();
  }
  // Destruction must finish the last frame, not cancel it or leave a live thread.
  Frame final{&pixels, 777};
  {
    sdk::render_detail::RenderWorker draining;
    check(draining.start());
    draining.submit(draw, &final);
  }
  expect(pixels, final.number);
  std::puts("PASS: frame completion, persistent reuse, restart and shutdown drain");
}
