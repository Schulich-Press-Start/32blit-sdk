---
title: Skinned meshes, skeletons and clips
nav_title: Rig files
order: 150
summary: The three text files skeletal animation uses: a mesh's bone weights, a skeleton's bones, and a clip's keyframes.
---

Skeletal animation needs three files next to each other: the mesh with its weights, the skeleton it bends, and the clips that move it. All three are plain JSON, version 1, and you can read or edit them by hand the way you read a `.material.json`. This page is the format reference for all three.

They are documented here so a tool, a script or a hand edit can produce them. The editor's glTF/GLB importer already writes all three (see [Meshes and model import](../editor/meshes-import.md)), so a rigged model usually needs no hand editing. Each loads through the same validated service as every other 3D asset - [[sdk::ProjectAssets::skeleton3d]] and [[sdk::ProjectAssets::animation3d]] - and the decoded result is a plain validated array you can drive from your own code.

## Bone weights inside a `.mesh.json`

A mesh may add a `skin` array beside `vertices` and `colors`: exactly one row per vertex, in vertex order.

```json
{
  "version": 1,
  "vertices": [[0,0,0,0,0,1,0,0],[1,0,0,0,0,1,1,0],[0,1,0,0,0,1,0,1]],
  "skin": [[0,200,1,55],[1,255,1,0],[0,128,1,127]],
  "primitives": [{"indices":[0,1,2]}]
}
```

Each row is `[bone_a, weight_a, bone_b, weight_b]`:

| Part | Range | Meaning |
| --- | --- | --- |
| `bone_a`, `bone_b` | 0 to 31 | Which bone of the skeleton pulls this vertex. |
| `weight_a`, `weight_b` | 0 to 255 | How much, in 256ths. They must sum to exactly 255. |

Two bones per vertex, no more - that is the whole budget of the CPU blend. You may write the bones in either order; the loader stores the heavier one first, and if both numbers name the same bone it becomes one weight of 255, which is how a rigid vertex is written. A mesh with no `skin` array is a static mesh and loads exactly as before.

## The skeleton: `.skel.json`

```json
{
  "version": 1,
  "bones": [
    { "name": "hips" },
    { "name": "spine", "parent": 0, "rest": [0,0.4,0, 0,0,0,1, 1,1,1] },
    { "name": "arm_l", "parent": 1, "rest": [0.2,0.8,0, 0,0.70710678,0,0.70710678, 1,1,1],
      "inverse_bind": [-1,0,0,0, 0,-1,0,-0.8, 0,0,1,0] }
  ]
}
```

| Field | Required | Meaning |
| --- | --- | --- |
| `name` | no | Label for the inspector; nothing in the game looks it up. |
| `parent` | no | Index of the bone this one hangs from, or -1 for a root. It must be an earlier bone, which is what makes a cycle impossible and lets the palette be built in one pass. |
| `rest` | no | The pose when nothing is animated: `[x,y,z, rx,ry,rz,rw, sx,sy,sz]`, the same ten numbers a `Transform3D` holds. Default is no transform. |
| `inverse_bind` | no | Twelve numbers, row-major 3×4. The inverse of the pose this bone had when the mesh was bound. Omit it and the loader uses the inverse of `rest`, which is right for a mesh modelled in bind pose. It must be invertible; a flat matrix is rejected, because it would silently squash the mesh. |

1 to 32 bones. A bone numbered *n* is the one a mesh's `skin` row calls *n*, counted from the top of this list.

## The clips: `.anim3d.json`

```json
{
  "version": 1,
  "clips": [
    {
      "name": "walk",
      "duration": 1.0,
      "tracks": [
        { "bone": 1, "keys": [
            [0.0, 0,0.4,0, 0,0,0,1, 1,1,1],
            [0.5, 0,0.45,0, 0,0.0872,0,0.9962, 1,1,1],
            [1.0, 0,0.4,0, 0,0,0,1, 1,1,1]] },
        { "bone": 2, "keys": [
            [0.0, 0.2,0.8,0, 0,0.70710678,0,0.70710678, 1,1,1],
            [1.0, 0.2,0.8,0, 0,0.2588,0,0.9659, 1,1,1]] }
      ]
    }
  ]
}
```

| Field | Required | Meaning |
| --- | --- | --- |
| `name` | yes | How a clip is looked up. Names must be unique in the file and 1 to 63 bytes. |
| `duration` | no | Seconds. If omitted it is the last key's time; if given it must be at least that, so it cannot silently truncate what you keyed. |
| `tracks` | yes | 1 to 32, one per animated bone: `bone` is the skeleton slot, `keys` is 1 to 256 keyframes. A bone with no track holds its rest pose. |

A key is `[time, x,y,z, rx,ry,rz,rw, sx,sy,sz]`. Time is seconds from the start of the clip, never negative, and strictly increasing within a track. Position and scale blend linearly between keys; rotation blends along the shortest arc. A quaternion that is not quite unit length is normalised on load, exactly like a mesh normal, so a wobble from an exporter cannot distort a pose.

## Loading them

The loaders sit beside `mesh3d` and behave the same way: cached while anything holds them, counted in `stats()`, and throwing `ProjectAssetError` with the file and field named.

```cpp
#include "game_scene.hpp"
#include "project_assets.hpp"
#include <memory>

std::shared_ptr<const sdk::SkeletonAsset3D> rig;
std::shared_ptr<const sdk::AnimationAsset3D> clips;

void load_actor(sdk::GameScene &game) {
  std::shared_ptr<sdk::ProjectAssets> assets = game.project_assets();
  rig = assets->skeleton3d("assets/rig/actor.skel.json");
  clips = assets->animation3d("assets/rig/actor.anim3d.json");
}
```

`MeshAsset3D::skin`, `SkeletonAsset3D::bones` and `AnimationAsset3D::clips` are decoded, validated arrays. Every rule on this page is enforced at load, with a message naming the file and the field: `skin[12] weights must sum to exactly 255.`, `bones[5].parent must be -1 or an earlier bone (0 to 4).`, `clips[0].duration must be at least the last keyframe time (1.000000s).` The editor runs the same checks before it saves a file, so a mistake surfaces while you are editing rather than at the next load.

The byte cost of all three counts against the project's 16 MiB converted-asset ceiling, so an over-large rig fails the load instead of exhausting memory at runtime.

## Where the blended pose goes

Blending a pose moves vertices relative to each other, and a normal mesh is frozen at creation. The renderer therefore offers [[sdk::Renderer3D::create_dynamic_mesh]] and [[sdk::Renderer3D::update_dynamic_mesh]]: the same triangle list and texture coordinates, but writable positions and normals, written in place with no allocation and no destroy/recreate.

Those three files plus a mesh that carries `skin` are what [[sdk::Animator3D]] plays. Put it on the entity that already has the `MeshRenderer3D`, name the skeleton and the clip file, and the scene does the rest at load: it resolves every bone's inverse bind once, converts each clip's key times into flat per-track arrays, and gives each primitive of the mesh a dynamic mesh of its own whose index list numbers only the vertices that primitive references. Then each fixed step it samples the keyed bones, rebuilds the bone palette, blends every vertex and rewrites each dynamic mesh in place. Nothing is allocated on that path, and a step in which nothing moved - a clip paused with `speed` 0, a non-looping clip past its end, `enabled` false, or a frame with no fixed steps - skips the palette, the blend and the rewrite entirely, so a frozen character costs nothing rather than paying its full price to stand still. See [3D scenes](3d-scenes.md#animating-a-mesh-animator3d) for the component and [3D performance](3d-performance.md#skinned-characters) for what it costs.

## Related

- [Preview animations](../editor/three-d.md#preview-animations) - play the clips and see the bones in the editor.
- [Meshes and model import](../editor/meshes-import.md) - importing models, and what the importer skips today.
- [Materials and textures](3d-materials.md) - the other mesh streams.
- [3D scenes](3d-scenes.md) - components, and how scenes load assets.
