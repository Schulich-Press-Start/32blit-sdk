#include "../component_draft.hpp"
#include "../scene_metadata.hpp"
#include "three_d_components.hpp"
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <limits>

namespace {
[[noreturn]] void fail(const char *expression,int line) {std::fprintf(stderr,"component_draft_test.cpp:%d: %s\n",line,expression);std::exit(EXIT_FAILURE);}
#define CHECK(x) do {if(!(x)) fail(#x,__LINE__);} while(false)

void unrelated_apply_preserves_pending_transform_and_rebases_inherited_channels() {
  sdk::Transform3D inherited;inherited.x=2;inherited.scale_x=3;
  editor::ComponentDraft<sdk::Transform3D> transform;transform.refresh(inherited);transform.value.x=7;
  sdk::MeshRenderer3D original_mesh;original_mesh.visible=true;
  editor::ComponentDraft<sdk::MeshRenderer3D> mesh;mesh.refresh(original_mesh);mesh.value.visible=false;CHECK(mesh.pending());mesh.applied();
  CHECK(transform.pending());CHECK(!mesh.pending());CHECK(transform.value.x==7);
  inherited.y=9;inherited.scale_x=4;transform.refresh(inherited);
  CHECK(transform.value.x==7 && transform.value.y==9 && transform.value.scale_x==4);
  const auto changes=transform.changes();
  CHECK((changes==editor::ComponentFields{{"x","7"}}));
  transform.applied();CHECK(!transform.pending());
}
void narrow_delta_stays_sparse_in_saved_prefab_instance() {
  sdk::SceneDocument scene({});sdk::SceneError error;
  CHECK(sdk::read_scene(scene,"scene 1 Draft\nprefab base\n  Transform3D x=2 scale_x=3\nentity instance : base\n","main.scene",{},error));
  sdk::Transform3D inherited;inherited.x=2;inherited.scale_x=3;
  editor::ComponentDraft<sdk::Transform3D> draft;draft.refresh(inherited);draft.value.x=7;
  const auto *type=sdk::component_info<sdk::Transform3D>();
  for(const auto &[name,value]:draft.changes()) {
    const auto *field=sdk::find_field(*type,name.c_str());CHECK(field);
    const std::string_view text=value;CHECK(scene.edit_field(1,type->id,uint8_t(field-type->fields),&text,error));
  }
  char text[4096];const int size=sdk::write_scene(scene,text,sizeof(text));CHECK(size>0);
  sdk::SceneDocument saved({});CHECK(sdk::read_scene(saved,{text,size_t(size)},"main.scene",{},error));
  const auto &instance=saved.objects()[1];
  const auto &component=saved.component(instance.first_component);
  CHECK(component.type==type->id);
  const auto &field=saved.field(component.first_field);
  CHECK(std::string_view(type->fields[field.field].name)=="x");CHECK(std::string_view(field.value)=="7");
  CHECK(field.next==sdk::scene_end); // scale / rotation retain prefab inheritance, not copied effective overrides.
  const auto local_member=field.field;
  const auto *scale=sdk::find_field(*type,"scale_x");const std::string_view updated="5";
  CHECK(saved.edit_field(0,type->id,uint8_t(scale-type->fields),&updated,error));
  CHECK(saved.edit_field(1,type->id,local_member,nullptr,error));
  CHECK(saved.objects()[1].first_component==sdk::scene_end || saved.component(saved.objects()[1].first_component).first_field==sdk::scene_end);
}
void invalid_draft_and_per_field_discard_survive_refresh() {
  sdk::Transform3D base;base.x=2;base.y=3;
  editor::ComponentDraft<sdk::Transform3D> draft;draft.refresh(base);draft.value.x=7;draft.value.y=8;draft.value.scale_x=0;draft.error="Scale must be positive";
  base.z=9;draft.refresh(base);
  CHECK(draft.value.scale_x==0 && draft.value.z==9 && draft.error=="Scale must be positive");
  draft.discard_field("x");CHECK(draft.value.x==2 && draft.value.y==8 && draft.value.scale_x==0);
  draft.discard();CHECK(draft.value.x==2 && draft.value.y==3 && draft.value.z==9 && draft.value.scale_x==base.scale_x);CHECK(!draft.pending());
}
void nonfinite_and_raw_drafts_survive_unrelated_revisions() {
  sdk::Transform3D base;base.x=3;
  editor::ComponentDraft<sdk::Transform3D> draft;draft.refresh(base);draft.value.x=std::numeric_limits<float>::quiet_NaN();
  draft.raw["x"]={"not a number","3"};base.y=9;draft.refresh(base);
  CHECK(std::isnan(draft.value.x) && draft.value.y==9);CHECK(draft.has_pending_raw());CHECK(draft.raw.at("x").text=="not a number");CHECK(draft.pending());
  draft.discard_field("x");CHECK(draft.value.x==3 && !draft.has_pending_raw() && !draft.pending());
  sdk::Sprite3D sprite;std::snprintf(sprite.clip,sizeof(sprite.clip),"idle");
  editor::ComponentDraft<sdk::Sprite3D> text;text.refresh(sprite);
  std::snprintf(text.value.clip,sizeof(text.value.clip),"long-animation");std::snprintf(text.value.clip,sizeof(text.value.clip),"idle");
  CHECK(!text.pending()); // Unused char-array tail bytes are not authored string overrides.
}
}
int main() {unrelated_apply_preserves_pending_transform_and_rebases_inherited_channels();narrow_delta_stays_sparse_in_saved_prefab_instance();invalid_draft_and_per_field_discard_survive_refresh();nonfinite_and_raw_drafts_survive_unrelated_revisions();std::puts("Component draft / sparse inheritance tests passed");}
