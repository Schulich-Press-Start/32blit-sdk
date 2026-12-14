#include "../component_draft.hpp"
#include "check.hpp"
#include "../scene_metadata.hpp"
#include "three_d_components.hpp"
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <limits>

namespace {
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
void invalid_draft_and_per_field_discard_survive_refresh() {
  sdk::Transform3D base;base.x=2;base.y=3;
  editor::ComponentDraft<sdk::Transform3D> draft;draft.refresh(base);draft.value.x=7;draft.value.y=8;draft.value.scale_x=0;draft.error="Scale must be positive";
  base.z=9;draft.refresh(base);
  CHECK(draft.value.scale_x==0 && draft.value.z==9 && draft.error=="Scale must be positive");
  draft.discard_field("x");CHECK(draft.value.x==2 && draft.value.y==8 && draft.value.scale_x==0);
  draft.discard();CHECK(draft.value.x==2 && draft.value.y==3 && draft.value.z==9 && draft.value.scale_x==base.scale_x);CHECK(!draft.pending());
}
void nonfinite_drafts_survive_unrelated_revisions() {
  sdk::Transform3D base;base.x=3;
  editor::ComponentDraft<sdk::Transform3D> draft;draft.refresh(base);draft.value.x=std::numeric_limits<float>::quiet_NaN();
  base.y=9;draft.refresh(base);
  CHECK(std::isnan(draft.value.x) && draft.value.y==9 && draft.pending());
  draft.discard_field("x");CHECK(draft.value.x==3 && !draft.pending());
  sdk::Sprite3D sprite;std::snprintf(sprite.clip,sizeof(sprite.clip),"idle");
  editor::ComponentDraft<sdk::Sprite3D> text;text.refresh(sprite);
  std::snprintf(text.value.clip,sizeof(text.value.clip),"long-animation");std::snprintf(text.value.clip,sizeof(text.value.clip),"idle");
  // Unused char-array tail bytes are not authored string overrides.
  CHECK(!text.pending());
}
}
int main() {unrelated_apply_preserves_pending_transform_and_rebases_inherited_channels();invalid_draft_and_per_field_discard_survive_refresh();nonfinite_drafts_survive_unrelated_revisions();std::puts("Component draft tests passed");}
