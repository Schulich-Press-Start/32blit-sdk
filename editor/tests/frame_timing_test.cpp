#include "../frame_timing_controls.hpp"
#include "tileset_descriptor.hpp"
#include "sprite_clips.hpp"
#include <cstdio>
#include <cstdlib>

namespace {
[[noreturn]] void fail(const char *expression,int line) {std::fprintf(stderr,"frame_timing_test.cpp:%d: %s\n",line,expression);std::exit(EXIT_FAILURE);}
#define CHECK(x) do {if(!(x)) fail(#x,__LINE__);} while(false)

void tile_duration_edit_undo_and_save_preserve_full_width() {
  sdk::TilesetDescriptor tileset;tileset.image="original.png";
  tileset.animations.push_back({"idle",1,{{1,100},{2,200}}});
  auto &value=tileset.animations.front().frames.front().duration_ms;
  for(const uint32_t wanted:{250u,70000u,UINT32_MAX}) {
    editor::FrameDurationDraft draft;draft.refresh(value);draft.text=std::to_string(wanted);
    editor::FrameDurationChange undo{"idle",0,1,value};
    CHECK(draft.pending());CHECK(draft.apply(value,UINT32_MAX));CHECK(!draft.pending());CHECK(value==wanted);
    auto json=nlohmann::json::object();sdk::write_tileset_descriptor(json,tileset);
    sdk::TilesetDescriptor saved;CHECK(!sdk::read_tileset_descriptor(nlohmann::json::parse(json.dump()),saved));
    CHECK(saved.animations.front().frames.front().duration_ms==wanted);
    CHECK(saved.animations.front().frames[1].duration_ms==200);
    const auto previous=undo.previous;undo.exchange(value);CHECK(value==previous);
    auto restored=nlohmann::json::object();sdk::write_tileset_descriptor(restored,tileset);
    CHECK(!sdk::read_tileset_descriptor(nlohmann::json::parse(restored.dump()),saved));
    CHECK(saved.animations.front().frames.front().duration_ms==previous);
    undo.exchange(value);CHECK(value==wanted);
  }
}
void invalid_duration_is_retained_and_never_mutates_authored_value() {
  uint32_t value=70000;editor::FrameDurationDraft draft;draft.refresh(value);
  for(const char *text:{"0","-1","4294967296","1.5","7ms",""}) {
    draft.text=text;CHECK(!draft.apply(value,UINT32_MAX));CHECK(value==70000);CHECK(draft.text==text);CHECK(draft.pending());
  }
  draft.reset(value);CHECK(!draft.pending());CHECK(draft.text=="70000");
  draft.text="250";value=90000;CHECK(!draft.apply(value,UINT32_MAX));CHECK(value==90000);CHECK(draft.text=="250");
  draft.reset(value);draft.text="4294967295";CHECK(draft.apply(value,UINT32_MAX));CHECK(value==UINT32_MAX);
}
void sprite_limit_is_independent_and_saved_values_do_not_widen_silently() {
  sdk::SpriteClips sprite;sprite.image="sprite.png";sprite.frame_width=sprite.frame_height=8;
  sprite.clips["idle"].frames.push_back({0,100});
  auto &value=sprite.clips["idle"].frames.front().duration_ms;
  editor::FrameDurationDraft draft;draft.refresh(value);draft.text="70000";
  CHECK(!draft.apply(value,60000));CHECK(value==100);CHECK(draft.text=="70000");
  draft.text="60000";CHECK(draft.apply(value,60000));
  sdk::SpriteClips saved;CHECK(!sdk::read_sprite_clips(nlohmann::json::parse(sdk::write_sprite_clips(sprite).dump()),saved));
  CHECK(saved.clips.at("idle").frames.front().duration_ms==60000);
}
}
int main() {tile_duration_edit_undo_and_save_preserve_full_width();invalid_duration_is_retained_and_never_mutates_authored_value();sprite_limit_is_independent_and_saved_values_do_not_widen_silently();std::puts("Frame timing edit / undo / persistence tests passed");}
