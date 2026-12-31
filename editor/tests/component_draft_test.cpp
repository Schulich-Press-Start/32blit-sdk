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
// Animator3D is the component whose fields are two Paths, a String and two bools at once, which is
// the combination that hides authoring mistakes: an untouched rig must save nothing at all, and the
// flags must save as scene bool text rather than 1/0.
void animator3d_draft_saves_only_edited_rig_fields() {
  sdk::Animator3D authored;
  std::snprintf(authored.skeleton,sizeof(authored.skeleton),"assets/actor.skel.json");
  std::snprintf(authored.animations,sizeof(authored.animations),"assets/actor.anim3d.json");
  editor::ComponentDraft<sdk::Animator3D> rig;rig.refresh(authored);
  CHECK(!rig.pending());CHECK(rig.changes().empty());
  std::snprintf(rig.value.clip,sizeof(rig.value.clip),"walk");
  rig.value.loop=false;
  const auto changes=rig.changes();
  CHECK((changes==editor::ComponentFields{{"clip","walk"},{"loop","false"}}));
  // A re-read of the document keeps the typed edits and rebases the rest, including the fields the
  // game cannot edit - speed and enabled - so Apply never writes a channel nobody touched.
  sdk::Animator3D reloaded=authored;
  std::snprintf(reloaded.clip,sizeof(reloaded.clip),"idle");reloaded.speed=2;reloaded.enabled=false;
  rig.refresh(reloaded);
  CHECK(std::strcmp(rig.value.clip,"walk")==0 && !rig.value.loop && rig.value.speed==2 && !rig.value.enabled);
  rig.discard_field("loop");
  CHECK(rig.value.loop && std::strcmp(rig.value.clip,"walk")==0);
  rig.applied();CHECK(!rig.pending());
}
int main() {unrelated_apply_preserves_pending_transform_and_rebases_inherited_channels();invalid_draft_and_per_field_discard_survive_refresh();nonfinite_drafts_survive_unrelated_revisions();animator3d_draft_saves_only_edited_rig_fields();std::puts("Component draft tests passed");}
