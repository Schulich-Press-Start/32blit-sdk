# Editor UI review: scene authoring, inspection, and menus

## Scope and evidence

This document retains the original source-cited UI audit and records its implementation status below. The application does not have one panel literally named **Scene**: scene work is distributed across **2D Viewport**, **3D Viewport**, **Entities**, **Prefabs**, and **Layers**. The findings use those actual names.

Reviewed: viewport navigation/tools, entity selection and component inspection, prefab/default controls, creation and object actions, relevant File/Edit/Game menus and dialogs, and the workspace containers that determine their space. Asset workspaces were sampled only where they establish an existing interaction convention. Renderer implementation, visual styling, game rules, and framework replacement are outside scope.

Evidence labels:

- **C — code/guide observed:** an explicit control, branch, ordering, state transition, or documented contract. Its location is cited. Predicted user cost remains a design inference, not an observed usability result.
- **V — existing image observed:** the checked-in [Pong editor screenshot](images/pong-editor.png), not a newly captured session. It shows a light-theme 2D workspace, nested tab strips, truncated right-panel tabs, and a substantial bottom file area. Its capture version/provenance is not established; it is not proof of the current 3D UI, expanded inspectors, current DPI behavior, or a regression.
- **H — validation needed:** a visual, discoverability, or usability hypothesis, with a specific proposed check below.

The original audit did not launch the editor or run implementation checks. Its source interpretation and existing screenshot are historical baseline evidence, not verification of the changes below. The C++ language-server query was unavailable because `clangd` was not on PATH, so the original evidence ledger uses drawing-code symbols and pre-implementation line ranges.

### Reading map

1. Fix draft loss and unintended overrides before cosmetic work: **EUI-001–002**.
2. Make the selected object, its components, and their value sources easy to reach: **EUI-003–008**.
3. Clarify action scope and keep controls from displacing the work: **EUI-009–015**.
4. Improve contextual feedback and small consistency gaps: **EUI-016–018**.
5. Keep the existing strengths; evaluate the proposed small changes before a larger layout change.

Priority is proposed, not a bug-tracker commitment: **P1** = protect authored intent/avoid losing edits; **P2** = substantial repeated friction or misleading scope; **P3** = lower-risk consistency/discoverability improvement. Severity describes the consequence: **high**, **medium**, or **low**. There is no evidence here of a critical data-corruption issue or of measured task-completion rates.

## Implementation status

The approved changes are implemented in the existing ImGui workspaces; no docking-framework or vector-rendering replacement was introduced. The [editor guide](../editor/README.md#entities-components-and-prefabs) describes the current authoring contract. The audit's behavior descriptions and line ranges below remain the original baseline.

| Finding | Implemented behavior |
| --- | --- |
| EUI-001 | Component drafts survive selection and asset reload; pending/error state is visible. Save, history and launch cannot silently omit drafts. Close offers Apply/Save/Close, Discard or Cancel. Apply-all validates one completed transaction. |
| EUI-002 | Native section Apply and gizmos write changed channels only; unrelated inherited fields are not pinned. Explicit field overrides remain deliberate. |
| EUI-003 | One component section owns native controls and all reflected advanced fields, including `Sprite3D.clip_bottom`; entities and prefabs share it. |
| EUI-004 | Filtered entity navigation and selected-object properties scroll independently; viewport selection reveals the selected row. |
| EUI-005 | Stable collapsible component headers, pending cues and selected-inspector Expand/Collapse actions. |
| EUI-006 | Effective values identify local/prefab/default provenance; reset labels name the destination, unknown defaults stay unknown, explicit empty values remain distinct. |
| EUI-007 | Parent3D relationship cues and Select parent navigation expose the real authored parent without changing it. |
| EUI-008 | Persistent authoring scene/map context, saved/unapplied state, read-only include cues and Reveal viewport action. |
| EUI-009 | Responsive action rows and bounded Scene tools/View options popups preserve viewport space. |
| EUI-010 | Named File creation routes and contextual object/scene creation actions, with local naming validation. |
| EUI-011 | Camera-from-view/make-active, selected-camera alignment and mesh-at-view-target labels disclose their scope. |
| EUI-012 | Consistent field labels/provenance/reset controls; numeric fields commit completed edits, not every drag frame. Native component drafts retain their own Apply boundary. |
| EUI-013 | Save and Close enumerates affected dirty resources and retains the view on invalid input or failed save. |
| EUI-014 | Saved-scene preview, project build and temporary Live context remain visibly distinct. |
| EUI-015 | View-only frame/guide settings are named separately from saved project rendering settings. |
| EUI-016 | Layer visibility, authored visibility/locking and painting target are labeled independently; layer property drafts apply as one map history step. |
| EUI-017 | Creation/duplicate/raw/native validation stays local and retains rejected input. Converter diagnostics remain bounded with an accessible close route and host-dependency guidance. |
| EUI-018 | Creation/edit dialogs use first-field focus, Enter/Cancel consistently. Existing session-only workspace layout remains intentional; optional persistent layout storage was not added. |

Additional source/visual-backed fixes include literal `##` asset/object labels, one-shot sprite-dependency preparation/error caching, transactional native map preview refresh, and copying native map metadata/property companions rather than a bare binary. Native Tiled import uses the single host converter; native/browser viewports share native projection/compositing. Particle authoring uses the shared seeded VFX emitter runtime and existing sprite/clip/audio assets.

Verification uses isolated original/generated projects, focused editor regressions, native/browser builds and actual surfaces. Native surface coverage is the attached **150% DPI display with the supported SDL software renderer**; accelerated capture is unverified, not evidence of an accelerated-rendering failure. Physical 100%/200% displays were unavailable and no synthetic DPI messages were used. Browser raw Tiled conversion, native 3D rendering and game launch remain deliberately unavailable; converted native assets and shared VFX authoring use the existing ZIP workflow.

## Original interaction model

| Area | Source-observed behavior | Consequence for the review |
| --- | --- | --- |
| Workspace | Three custom dock regions; tabs can move via drag/drop or each dock's `+`. Default 2D split ratios are 0.66 left and 0.64 top; the 3D/Meshes primary layout uses 0.75 and 0.82 and adds Inspector/Project Files toggles. | 3D already has a viewport-first treatment. Do not propose it as missing. 2D's main region occupies roughly 42% of the workspace rectangle versus roughly 62% for 3D before gaps, tabs, and controls; these are code-derived proportions, not measured useful image areas. [S1] |
| Scene context | Entities, Prefabs, Layers, tile brush context, and several commands follow one `active_scene_`, including when another asset workspace is shown. | Context needs to be explicit at the point of editing; this need not require changing ownership or document routing. [S2] |
| Entities | Flat selectable rows, followed by selected-object actions and inspector in the same panel content. | The object list and inspector compete vertically rather than having independent scroll areas. [S3] |
| Prefabs | Each prefab is an independently expandable tree row. Its entire inspector is drawn inline when expanded; Rename remains available while collapsed. | Expanded-information usability is as important as the collapsed list. [S3] |
| Ordinary components | Noncollapsible separator headings; textual field/value/source summaries; specialized choice/boolean/asset pickers where available; otherwise a field popup with Set/Reset. | Numeric text editing, immediate picker changes, and popup transactions coexist. [S4] |
| Native 3D components | Separate typed inspector, usually default-open sections, advanced quaternion disclosure, staged values and component Apply/Restore. Generic component headings and override-removal controls are drawn afterwards. | This introduces another edit state and splits component ownership across two presentations. [S4, S5] |
| Persistence | Scene/map dirty state derives from committed document revisions. Save targets scene or map according to panel focus/paint mode; Save All covers documents/workspaces. Browser Save remains an in-memory operation until ZIP export. | “Edited control”, “changed scene”, “saved file”, and “running player” are distinct states. [S6, S7, S8] |
| Playback | Preview Viewport is an external generic player using saved data, not an embedded play mode. Live edits are temporary. | Preserve those separations and explain them visibly rather than implying an in-editor simulation. [S7] |

## Findings and proposed changes

### EUI-001 — Native 3D drafts are neither protected nor represented by the scene's saved state

**High severity · P1 · C; practical discoverability impact H**

**Where:** `ScenePreview::draw_three_d_inspector`, `commit_three_d`, `ThreeDPreviewContext::invalidate`, and `ScenePreview::dirty`; Apply/Restore in every native 3D section. [S5, S6]

**Current behavior:** controls change an `Inspector` draft, not scene fields. The draft has no pending/changed flag, while the scene dirty indicator only compares scene revisions. A clean scene can therefore still contain edited-looking controls that Save/Save All does not serialize. Any scene revision change reloads the *whole* inspector draft from effective values; committing one section explicitly invalidates that object draft. Thus editing Transform, then applying Mesh, drops the unapplied Transform draft on the next inspector refresh. An edit to another entity followed by returning can have the same effect; merely selecting away without a revision change is not itself guaranteed to discard it. Reload 3D Assets clears the draft map. Some validation failures also invalidate the draft, while other sections retain their invalid input.

**User cost:** apparent edits can disappear without a discard decision; a saved scene indicator can be mistaken for “the values on screen are saved”. This is a source-derived failure path, not a reproduced session.

**Minimal change:** keep the existing Apply model initially, but track pending changes per component, label them **Unapplied**, disable Apply when unchanged, and rename Restore to **Discard edits**. Apply one section must not reset other pending sections. Save/close/reload/asset refresh must either resolve pending drafts explicitly or clearly explain that they are excluded and offer Apply/Discard/Cancel as appropriate. Retain invalid input alongside a field-level message. Motion needs the same discard action as other sections. Do not silently auto-apply invalid values or report Save success for unresolved draft edits.

**Rationale:** the visible state should explain whether an edit belongs to a control draft, the authoring document, or a saved file. The editor's material workspace already tracks a changed draft and disables its Apply button when unchanged; reuse that interaction vocabulary rather than adding another model. [S9]

**Tradeoffs/limits:** this needs real draft lifecycle work, not just a label. A later switch to edit-on-commit is possible, but drag changes must remain one undoable transaction, and expensive/invalid intermediate asset states must not be applied every frame.

### EUI-002 — A narrow 3D edit writes a broad set of local overrides

**High severity · P1 · C**

**Where:** `fields_of`, `commit_three_d`, native inspector `commit`, and the transform-gizmo commit in `draw_three_d`. [S5, S10]

**Current behavior:** `fields_of(value)` serializes every registered field of a component; Apply passes that entire list to `edit_field`. Moving a gizmo likewise commits all Transform3D fields, not just the changed transform channels. Starting from effective inherited/default values means a small change can author local values for previously inherited fields. The inspector warns that Apply writes entity overrides, but does not state that it writes *all* fields, including unchanged/undisplayed ones.

**User cost:** later prefab/default changes may stop propagating for fields the user never intended to override. The saved scene can acquire meaningful override state without a corresponding visible field decision.

**Minimal change:** retain the original local/inherited provenance with the draft and commit only edited fields/channels. Provide an explicit **Override** action when a user intentionally wants to pin a value equal to its inherited value. Surface the number of local overrides in the component header and preserve field-level **Use prefab/default** actions.

**Rationale:** the guide promises entity override → prefab → C++ default precedence and sparse local resets. Editing should preserve that contract, not require auditing every untouched field after Apply. [S8]

**Tradeoffs/limits:** comparing final values alone cannot distinguish “unchanged” from “explicitly pin this value”; the explicit override action matters. Grouped transform editing must retain normalization/validation and one-step undo. Do not change persisted component defaults or transform coordinate spaces as a UI shortcut.

### EUI-003 — Native 3D splits component ownership and hides an advanced field

**Medium severity · P2 · C**

**Where:** `draw_three_d_inspector` followed by `draw_object` in both entity and prefab paths; the `native_editor` early continuation in `draw_object`. [S3, S4, S5, S11]

**Current behavior:** nonprefab native 3D components use the typed inspector, then generic headings/removal/override controls later. Their generic field editor is skipped. Sprite3D `clip_bottom` is declared in the component but is not exposed by the typed Sprite3D or shared billboard controls. The latter do expose Visible, Lit, and Alpha cutoff; those are not missing fields. A newly local field cannot be created through the “Local field overrides” reset list. Changing to 2D view exposes the ordinary field path, but that is not a discoverable advanced-edit workflow. Expanded prefabs run the typed inspector *and* the full generic field editor, because `native_editor` excludes prefabs.

**User cost:** users cannot predict where the complete component is editable, can see two competing editors for prefab values, and must leave the relevant viewport to access some fields.

**Minimal change:** one component heading and one ownership/provenance presentation per component, with typed common controls plus an **Advanced / all fields** disclosure covering reflected fields not otherwise represented. Use that same presentation for entity, prefab, and read-only views. Put remove/reset controls in that component header rather than a second component block below.

**Rationale:** progressive disclosure should hide complexity, not remove capability or duplicate the authoritative editor. The existing advanced quaternion section is a useful local pattern. [S5]

**Tradeoffs/limits:** custom fields must remain editable without a bespoke widget; preserve registry-driven names/types and raw-value repair. An advanced field must not bypass the same component validation as common controls. This does not propose exposing runtime-only state as authored data.

### EUI-004 — The entity list pushes its own inspector out of reach

**Medium severity · P2 · C; scrolling threshold H**

**Where:** `ScenePreview::draw_objects`, hosted by `Workspace::draw_region`'s single content child. [S1, S3]

**Current behavior:** all entity rows precede the selected entity's actions and details. There is no list-height bound, independent inspector scroll area, or filter in this path. Viewport selection changes `selected_` but does not reveal the inspector or scroll its content into view. Prefab rows can independently expand into long inspectors among other rows.

**User cost:** selection can succeed without its editable data being visible. More entities or more expanded prefab data increases travel between selection, actions, and values.

**Minimal change:** inside the existing Entities panel, give the list a bounded/resizable scrolling child and the selected-object inspector the remaining space; keep the selected-object heading/actions visible. Add a name/key filter. For Prefabs, prefer a compact selected-prefab list plus the same inspector, or initially allow only one expanded inspector while retaining a way to compare later. A separate dockable Inspector is an optional structural step, not a prerequisite.

**Rationale:** separate navigation from selected-item properties without forcing an additional permanently visible panel. Do not solve this solely by making the right dock wider.

**Tradeoffs/limits:** a split consumes some space in short docks; permit a compact list/picker mode. Auto-reveal should not steal keyboard focus or repeatedly jump the user's scroll. Keep Rename available for collapsed/read-only-source prefab rows.

### EUI-005 — Component disclosure is inconsistent and too coarse for expanded objects

**Medium severity · P2 · C; optimal defaults H**

**Where:** `draw_object` uses `SeparatorText` for every ordinary component; native sections use `TreeNodeEx(...DefaultOpen)` except Motion; prefab inspectors nest under object tree nodes. [S3, S4, S5]

**Current behavior:** ordinary components cannot collapse. Most native components start expanded, with another set of ordinary component headings below. Paths/source information and per-field provenance are repeatedly stacked with values and action buttons. The native Motion section starts collapsed, but users cannot apply a comparable disclosure strategy to arbitrary/custom components.

**User cost:** expanding an object or prefab can expose far more information than the current task needs, obscuring neighboring components and primary actions.

**Minimal change:** consistent collapsible component headers containing component name, source/override summary, and an action menu. Preserve per-object/component disclosure during the session; initially open the commonly edited Transform and newly added component, not necessarily every component. Put source path, raw type information, and local-override inventories in an **Advanced / source** area, keeping essential read-only/inheritance badges visible even when collapsed. Provide **Expand all / Collapse all** as optional inspector actions.

**Rationale:** make expansion reveal a meaningful next level; do not make users choose between a completely collapsed object and every field. This should reuse ImGui disclosure/table primitives, not introduce a new UI framework.

**Tradeoffs/limits:** over-collapsing can hide errors or pending drafts. Headers must carry error/pending counts and offer reveal-on-demand; do not auto-open every section on every frame or hide required fields to make the view look tidy.

### EUI-006 — Effective defaults and reset destinations are hard to inspect before acting

**Medium severity · P2 · C**

**Where:** ordinary field display/edit popup in `draw_object`, native “Local field overrides”, and `field_default`. [S4, S8]

**Current behavior:** ordinary fields distinguish “set here”, “inherited”, and component default in text, which is valuable. However, the general display resolves an actual default mainly for enum/boolean fields (plus special Door handling); other available defaults can appear only as **Uses component default**. Reset is nested behind Edit or **Edit text / Reset** and exists only when a local value is present. Native resets live in a separate collapsed list; **Restore** instead discards a draft, not an authored override.

**User cost:** users cannot always see the effective number/string or what reset will do; “Restore”, “Reset”, and “Use prefab/default” refer to different state transitions.

**Minimal change:** show the effective value whenever exported/native default metadata is available and label its source **Local**, **Prefab: key**, or **Component default**. Use **Default unavailable** honestly when unknown. Put **Use prefab value** or **Use component default** beside an overridden field/in its row menu, with the destination value in a tooltip or confirmation for a group reset. Reserve **Discard edits** for drafts and **Revert file** for disk state. Distinguish an explicit empty string from removal of an override.

**Rationale:** inheritance is part of the authored model, not diagnostic trivia. Preserve the existing excellent distinction between blank Sprite clip and removing its local override. [S8]

**Tradeoffs/limits:** unknown custom defaults must not be invented as zero/empty. Badges should include text/tooltips, not color alone. Removing local component overrides is different from deleting an inherited component; retain that restriction and name the action accordingly.

### EUI-007 — The 3D parent relationship is invisible in entity navigation

**Medium severity · P2 · C; structural enhancement H**

**Where:** flat entity rows in `draw_objects`; Parent3D definition; generic field editor. [S3, S4, S11]

**Current behavior:** Parent3D defines a real local-to-parent transform relationship, but entities are still listed flat and the parent reference is edited through the ordinary raw text field path. The guide requires `parent=@entity_key`. The list does not communicate ancestors, descendants, or the selected object's local-space context.

**User cost:** moving a parent can affect apparently unrelated rows; users must remember keys and understand raw reference syntax to author a hierarchy.

**Minimal change:** first add a Parent entity picker with None, key/name/source, and a **Select parent** action; label transform values **Local to parent X** or **World (no parent)**. Add optional tree presentation of actual Parent3D relationships, keeping a flat/filter view. Initially make this a selection/navigation tree; do not imply drag-to-reparent until its transform-preservation and validation behavior is designed.

**Rationale:** expose the engine's existing relationship; do not invent a hierarchy for flat 2D scenes or confuse prefab inheritance with transform parenting.

**Tradeoffs/limits:** unresolved/cyclic/invalid data still needs a visible diagnostic and raw repair path. Any future reparent command must explicitly choose keep-world versus keep-local, respect read-only sources, validate physics constraints, and be undoable. No runtime or scene-format redesign is required by this recommendation.

### EUI-008 — Inspectors lack a persistent active-scene context header

**Medium severity · P2 · C; wrong-context frequency H**

**Where:** `scene_context`, Entities/Prefabs/Layers routing, `draw_object`, and File target routing. [S2, S4, S6]

**Current behavior:** the context is the last active scene whenever a viewport panel remains open, not necessarily the asset workspace currently in front. Component inspectors show object/source information after selection, but the object list, Add Entity, Add Prefab, and layer controls do not start with a persistent active-scene filename/status. Included objects are marked read-only after inspection; list rows do not carry that distinction. File Save/Undo target can also change with panel focus or paint mode.

**User cost:** creating/editing in a stale scene or trying to modify an included object requires reconstructing context from tabs, selection, and source text elsewhere.

**Minimal change:** header such as **Scene: scenes/room.scene · Unsaved**, with **Reveal viewport**; for Layers show **Map: scenes/room.map** and current paint target. Add subdued read-only/include and prefab-instance indicators to rows. Preserve the filename in Save/Revert/Undo target tooltips or a small status line.

**Rationale:** document identity and editability belong near the action. The existing source path and “Read-only source” messages are good information; make their essential meaning visible earlier.

**Tradeoffs/limits:** long paths need wrapping/ellipsis plus full tooltip; avoid repeating an entire path on every row. Do not silently change the active scene when selecting a referenced source or asset.

### EUI-009 — Expanded Scene tools and unwrapped rows can consume the viewport

**Medium severity · P2 · C; actual clipping/space sufficiency H**

**Where:** `draw_three_d` toolbar/Scene tools, `draw_viewport` 2D toolbar, `Workspace` split ratios/minimums. [S1, S10, S12]

**Current behavior:** 3D creation controls are correctly collapsed under Scene tools by default. Opening it inserts navigation help, several asset pickers, placement buttons, a selection picker, and grid settings *above* the image. Persistent controls also occupy long `SameLine` rows. The canvas consumes only the remaining rectangle and returns when it becomes too small. The 2D toolbar grows further in paint/terrain mode. Width-aware wrapping is not implemented in these drawing paths. Splitter minimums are only about 2.5 frame heights, not a guarantee of usable content.

**User cost:** a disclosure intended to reveal options can displace the thing being edited; narrow/docked/high-DPI layouts may hide controls or require horizontal travel. The existing Pong screenshot demonstrates historically cramped tabs, not current toolbar clipping. [V]

**Minimal change:** keep selection/transform mode/framing in a compact persistent toolbar; group view overlays in a clearly named **View options** popup. Move creation into an **Add…** popup or bounded scrollable tool popover, keeping the image rectangle stable. Wrap or overflow action rows based on available width. Offer a 2D equivalent of the existing hide-side/bottom toggles rather than changing all default splits immediately.

**Rationale:** viewport-first is already the 3D direction. Extend it to the expanded state, not just the collapsed screenshot.

**Tradeoffs/limits:** frequently used tools must not become hover-only or require repeated deep menus. A popup needs keyboard focus/escape behavior and should not cover the placement target. Establish minimum usable dimensions from validation rather than assuming a universal pixel width.

### EUI-010 — Creation and object actions are discoverable in different, nonobvious places

**Medium severity · P2 · C; preferred access path H**

**Where:** viewport tab `+`/`draw_new_asset`, dock `+`, `draw_add_object`, component combo, selected entity actions, `draw_three_d`, and File creation menu. [S1, S3, S12, S13]

**Current behavior:** one `+` moves/opens panels, a nested `+` creates scenes/maps, Add Entity/Add Prefab create scene objects, Add Component changes the selection, and Scene tools places 3D objects. File creates UI/VFX/material assets but does not expose the same scene/map creation entries. Entity Rename/Duplicate/Delete are below the entity list; the reviewed entity/canvas paths do not offer equivalent object context menus. Right-click is already meaningful for 2D tile picking and 3D orbiting.

**User cost:** users must first identify the right panel and plus level; creating an asset, creating an entity, adding a component, and opening a panel are easy to conflate.

**Minimal change:** retain both plus affordances with explicit tooltips, add a common **File → New → 2D Scene / 3D Scene / Tilemap / …** entry using the existing creation workflows, and an **Add…** entry near scene context for object/component creation. Put selected-object actions in a compact persistent header and optionally a row context menu; show the target key in the menu title. Label **Duplicate entity…**, **Rename key…**, and **Remove component** explicitly.

**Rationale:** offer a discoverable named path and a contextual shortcut to the same action, not two different implementations. The Project Files context menu is an existing local precedent. [S14]

**Tradeoffs/limits:** do not steal right-drag orbit or right-click tile sampling to force a universal viewport menu. A row menu or explicit button is sufficient initially. No request here to add primitives, asset kinds, or duplicate workflows unsupported by the engine.

### EUI-011 — Similar camera/placement labels have materially different scope

**Medium severity · P2 · C**

**Where:** `place_three_d`, Scene tools **Camera From View**, inspector **Set Saved Camera From View**, mesh drag/drop, and 2D sprite drop. [S5, S10, S12, S15]

**Current behavior:** Scene tools Camera From View *creates* a camera entity and deactivates existing editable active cameras; the inspector action edits the selected camera's transform. Mesh placement, including mesh drag/drop, uses the authoring view target, not a drop-position raycast. 2D sprite drag/drop instead creates at the cursor with snapping. The explicit mesh button says Place At View Target, but the drag tooltip only says drag into a 3D scene.

**User cost:** a user may expect to align the selected camera, preserve the current active camera, or place a mesh under the cursor. Those are different saved mutations.

**Minimal change:** name the creation action **Add camera from view (make active)** and the inspector action **Align this saved camera to view**. Explain that camera creation deactivates the prior active camera, and preserve its one undo transaction. Use **Drop to add at view target** for current mesh drag behavior; show the target marker/preview if available. State placement location consistently for sprite, light, world UI, and mesh buttons.

**Rationale:** verbs should identify create versus edit, target, and important side effects. Preserve navigation's independence from the saved game camera.

**Tradeoffs/limits:** true cursor-ground placement requires a plane/surface policy and is not a copy change. Keep the deterministic current target behavior unless that policy is explicitly designed; do not guess a surface or silently change the active camera while merely navigating.

### EUI-012 — Field rows use inconsistent alignment, labels, and editing idioms

**Medium severity · P2 · C; visual layout quality H**

**Where:** ordinary `draw_object` fields, `draw_add_component`, native `drag_xyz`/`property_label`, mesh choice controls, and Layers Order. [S4, S5, S8, S16]

**Current behavior:** ordinary fields stack a formatted value/source line with a picker/checkbox and Edit button; numeric values generally require a popup text entry. Adding prefab components nests optional text values below checkboxes. Some native controls use full-width label-above helpers; others retain label-after-widget ImGui defaults; native mesh fields show raw names such as `texture_mapping`. Layer Order commits on Enter, ordinary popups use Set, native sections use Apply, and picker/boolean changes are immediate document edits.

**User cost:** scanning labels/values and predicting when changes commit requires learning each field's path. The same kind of value is not edited consistently across entity, prefab, and native modes.

**Minimal change:** adopt one responsive property-row convention using existing ImGui tables or stacked label-above rows: readable label, value widget, source/reset affordance. Use typed numeric controls for numeric fields, named choices for enums, checkboxes for booleans, and pickers for references/assets, retaining **Edit raw value…** for repair. Provide units/axis labels where metadata or built-ins actually define them. Document one commit rule per editor family; after EUI-001, converge deliberately rather than only renaming buttons.

**Rationale:** reuse the full-width native helpers and existing named-choice support; no new renderer or styling system is needed. A friendly label can retain the exact serialized name in a tooltip/advanced view.

**Tradeoffs/limits:** raw custom names and unknown units must remain accurate; do not invent ranges or humanize identifiers destructively. Inline number dragging needs keyboard entry, precision, validation, and undo coalescing. A two-column table should switch to stacked rows in narrow docks.

### EUI-013 — Closing a dirty viewport file does not offer a save-and-close path

**Medium severity · P2 · C**

**Where:** `Editor::draw_scenes`, **Close unsaved file?** modal; shared map loss logic. [S13]

**Current behavior:** the modal identifies the scene/map tab path and offers only **Discard and Close** or **Cancel**. The tab's dirty dot can represent either the scene or its associated map; closing the last relevant view can discard both. The modal does not enumerate those dirty resources, although its close logic handles shared map ownership.

**User cost:** users who want to keep edits must cancel, choose the correct save target/Save All, and close again; the displayed path can understate what is being discarded.

**Minimal change:** enumerate dirty scene/map resources that would actually be lost and offer **Save and Close**, **Discard and Close**, **Cancel**. Keep the modal open on any save conflict and reveal the diagnostic. Resolve unapplied native drafts explicitly as part of EUI-001. Reuse shared-map ownership rules so closing one view does not misleadingly promise to discard a map still used by another.

**Rationale:** close should be a complete, safe local workflow. The existing File Revert dialog already identifies a file and warns when other map views are affected. [S6]

**Tradeoffs/limits:** save only the relevant resources, unless the button explicitly says Save All. Do not replace external-change protection or automatically save unrelated drafts to make close succeed.

### EUI-014 — Launch controls explain saved/external scope mainly on hover

**Medium severity · P2 · C; naming interpretation H**

**Where:** `draw_header` Game/Preview/Play/Build & Run/Dev actions; `draw_live`; guide's playtest table. [S7]

**Current behavior:** the guide and Preview tooltip carefully distinguish saved selected-scene generic preview, game-specific C++ builds, packaged Play, and temporary Live inspection. Preview/Build/Dev are disabled with unsaved document changes. The top-level label **Preview Viewport** can nevertheless sound like playing the embedded view; the destination scene/player and why a disabled action is unavailable are primarily hover information. Live correctly says **Temporary changes only**.

**User cost:** a new user can expect unsaved authoring values or game rules in a generic external preview, or wonder why a control is unavailable. Native 3D drafts compound this because they are outside the ordinary dirty guard. [EUI-001]

**Minimal change:** keep a concise visible launch summary, such as **Saved scene → external generic player**, with the selected path accessible next to the action. Consider **Preview saved scene…** as the user-facing action name, with the existing terminology explained during migration. Group launch choices without removing fast access to the primary one. Show a short **Save changes first** reason when the primary action is disabled. Preserve the Live temporary-state label and add **Authoring** context to scene inspectors.

**Rationale:** align labels with the existing, intentional runtime boundary; do not turn the editor into a second game runtime.

**Tradeoffs/limits:** toolbar space is limited; avoid repeating the whole guide in the menu bar. Scope text should identify the actual selected/fallback scene. Packaged Play need not gain a false promise that it runs the active scene or freshly built code.

### EUI-015 — View-only game guides and saved rendering settings are separated but easy to confuse

**Low severity · P3 · C; comprehension H**

**Where:** 2D View → Game width/height/Apply Game Size, 3D Game frame, File → Project Rendering. [S8, S12, S17]

**Current behavior:** 2D “Game Size” changes only a per-open-tab guide and is not a player resolution setting. Project Rendering saves actual project settings and applies on a subsequent player launch; resolution choices save immediately, while FPS/interpolation require Save Rendering. The guide explains these distinctions, and the rendering menu has helpful explanatory text.

**User cost:** similarly named controls suggest a common persistence/effect scope; users may resize a guide and expect the game window/render target to change.

**Minimal change:** rename 2D controls **Guide size (pixels)** / **Apply guide size**, display **View only · not saved to game**, and label 3D Game frame as a guide. Keep Project Rendering's existing explanatory text, adding a small **Saved immediately** indication for resolution and consistent “next launch” feedback after a successful change. A tooltip/link from guide options can point to Project Rendering without changing it.

**Rationale:** explain scope rather than merging fundamentally different controls.

**Tradeoffs/limits:** 2D games may choose resolution in code; do not imply Project Rendering's 3D setting controls every 2D game. Do not dirty project files when a view-only guide changes.

### EUI-016 — Painting target and visibility are correctly separate, but the distinction is not labeled in Layers

**Medium severity · P2 · C; novice interpretation H**

**Where:** `TilePreview::draw_layers`, `ScenePreview::draw_layers`, paint toolbar/status. [S12, S16]

**Current behavior:** checkbox controls layer visibility; clicking the name selects the painting target. The visibility checkbox has a hidden widget label and no local explanatory tooltip in this loop. Order explains its Enter-to-apply and lower-in-front rule only on hover. The viewport already supplies blocked-paint explanations and a brush-to-target tooltip, and distinguishes tile/solidity modes.

**User cost:** a checkbox can look like layer activation; an invisible or different selected target then makes painting appear broken or surprising. Selecting Layers also changes the File Save/Undo target to map data. [S6]

**Minimal change:** label/tooltip the visibility affordance **Visible in editor**, show **Paint target: layer name** persistently when painting, and make selected-target styling distinct from visibility. Add concise inline **Lower order draws in front · Enter to apply** when Order is focused. Label the Entities checkbox **Show entities overlay** so it cannot be confused with scene membership. Preserve existing blocked-state explanations.

**Rationale:** explain two intentionally independent controls; do not combine selection and visibility or alter render-order semantics.

**Tradeoffs/limits:** eye icons alone would not fix meaning and may be less accessible; keep text/tooltips and keyboard-operable controls. Solidity brushes legitimately need no tile layer; target text should say so rather than showing an irrelevant layer requirement.

### EUI-017 — Feedback is detached from some actions and is not equally persistent

**Medium severity · P2 · C; visibility impact H**

**Where:** shared `notice_` display, Duplicate popup, ordinary field popup, native inspector, and viewport status. [S3, S4, S5, S12]

**Current behavior:** many failures share `notice_`, rendered at the top of the object panel and/or below the native inspector/above the canvas. Duplicate's popup contains its field and Create copy but no local error text; failed creation can put the reason behind the still-open popup in the underlying panel. Native section validation differs on retaining draft values. An unrelated successful edit clears the shared notice.

**User cost:** users may repeat a refused action without seeing why, or lose the offending value while trying to understand a message. Repeated notices also add vertical noise.

**Minimal change:** put validation beside the field/action in its popup or component, retain the invalid draft, and show a small component/header error summary if the detail is collapsed. Clear a message when that input is corrected or explicitly dismissed, not merely because another operation succeeded. Keep concise viewport-wide resource/render diagnostics near the viewport; do not turn all errors into blocking modals.

**Rationale:** feedback should identify both the rejected input and the action's unchanged result. Existing Add Component/rename dialogs already keep error text in the action context. [S4, S18]

**Tradeoffs/limits:** use stable error ownership, not a second unrelated notification system. Do not hide include/read-only or resource-load failures behind only a generic red badge; preserve actionable paths and error detail.

### EUI-018 — Session-only layout and inconsistent dialog entry behavior add avoidable relearning

**Low severity · P3 · C; frequency H**

**Where:** Workspace state/ImGui settings, Add Entity/Prefab and Duplicate popups, New viewport file modal, New Layer and Rename dialogs. [S1, S3, S13, S18]

**Current behavior:** dock ratios/open panels/order and shortcut choices reset on restart, as documented; theme persistence is a separate established feature. Entity/Prefab and Duplicate popups do not explicitly set initial input focus or accept Enter as their creation action, while New Layer and several other dialogs do. Add Entity/Prefab and Duplicate do not expose an explicit Cancel button; the field popup also relies on popup dismissal when not setting/resetting. These are nonmodal popups, so this is not a claim that users are trapped.

**User cost:** users repeatedly restore a useful workspace and encounter inconsistent typing/accept/dismiss behavior in closely related authoring tasks.

**Minimal change:** standardize first-field focus, Enter-to-submit when valid, visible Cancel, and disabled/inline validation in related create/duplicate/edit workflows. Label actions that open a naming dialog with an ellipsis where useful. Separately consider small editor-user preferences for panel arrangement, ratios, and shortcuts plus **Reset workspace**; never save these into project scenes/assets. Browser persistence can remain explicitly session-only if durable storage is intentionally out of scope.

**Rationale:** reuse the existing New Layer/Rename focus and validation pattern; consistency is higher value than a cosmetic dialog redesign. Persistent workspace is optional and lower priority than reliable edits.

**Tradeoffs/limits:** Enter must not submit a multiline editor or bypass disabled validation. Escape/click-away should not silently discard a consequential pending transaction. Restored layouts need clamping to the current display/DPI and an obvious reset; no dependence on desktop-only facilities for shared authoring controls.

## Recommended sequence

### High-value quick wins

These are deliberately smaller than a new docking framework or inspector rewrite; they still require normal implementation review and targeted verification.

| Order | Change | Findings | Why first |
| --- | --- | --- | --- |
| 1 | Add explicit pending-draft messaging and prevent a section Apply from discarding other pending sections; fix the lifecycle before presenting this as complete. | EUI-001 | Protects edits; labels alone are insufficient. |
| 2 | Expose reset destination/value, accurately show known effective defaults, and label Discard versus Reset. | EUI-006 | High explanatory value without changing scene format. |
| 3 | Add active scene/map header, include/read-only row cues, and persistent selected target context. | EUI-008, EUI-016 | Reduces ambiguity across all current layouts. |
| 4 | Rename camera creation/alignment and describe mesh drop-at-target behavior. | EUI-011 | Small label/tooltip changes disclose real side effects. |
| 5 | Add local Duplicate validation, consistent focus/Cancel/Enter, and Save and Close with dirty-resource enumeration. | EUI-013, EUI-017–018 | Completes common task loops and makes failures actionable. |
| 6 | Add File → New scene/map aliases and clarify view-only guide labels. | EUI-010, EUI-015 | Gives new users a named route without removing efficient shortcuts. |

### Larger but bounded structural changes

1. **One component inspector contract:** common typed controls plus complete advanced reflected fields; per-field provenance/reset; component disclosure; consistent draft/commit behavior. Complete EUI-001–003 and EUI-005–006 together enough that no hidden second editor becomes the real authority. Preserve sparse overrides and custom-component coverage.
2. **Navigation versus properties:** independently scrollable entity/prefab navigation and selected-object details, optional later dockable Inspector. Implement a filter and selection reveal before a large hierarchy feature. A Parent3D navigation tree is an additive view of real relationships, not a new scene model.
3. **Stable viewport/control boundary:** responsive persistent toolbar, bounded creation/options UI, and optional workspace persistence. Measure the expanded state on small windows/DPI, not only an attractive collapsed screenshot.

These are suggestions, not implemented changes or a commitment to expand the editor into Godot/Unreal/Blender. No new framework, asset library, game behavior, or document format is implied.

## What should stay unchanged

- **Viewport-first 3D foundation:** independent authoring camera, full available image rectangle, optional game-frame guide, compact orientation gizmo, collapsible Scene tools, and toggles for auxiliary areas are already present. Preserve them while improving expanded/narrow states. [S1, S10]
- **Transactional edit safety:** completed gizmo drags and paint strokes remain single undo steps; cancellation and validation must not silently mutate authored data. Do not implement immediate numeric editing as one history entry per rendered frame. [S8, S10, S15]
- **Sparse prefab model:** local → prefab → runtime default, explicit empty versus inherited value, and refusal to remove inherited components at the instance are coherent rules. Make them visible; do not flatten them into copied values. [S4, S8]
- **Registry extensibility:** named enums, exported defaults when available, custom reflected fields, and raw repair paths must survive a nicer typed inspector. Unknown metadata should remain honest. [S4, S8, S11]
- **Authored/saved/live separation:** authoring preview is not game simulation; the generic external player is not project-specific C++; Live is temporary. Improve wording without falsely merging these systems. [S7]
- **File safety:** conflict detection, non-overwriting creation/import, read-only include rules, project-wide rename explanations/explicit history boundary, referenced-asset protection, and destructive-file confirmation should remain. Do not bypass these to make dialogs shorter. [S9, S13, S14, S18]
- **Useful map affordances:** visibility versus painting target, brush preview, blocked-state reasons, cursor-centered zoom, shared scene/map history, and deliberate all-layer property validation are substantive strengths. [S8, S12, S16]
- **Lightweight native/browser architecture:** prefer small ImGui tables, child regions, popups, and existing metadata. Do not copy another editor's framework, proprietary assets, icons, source, or entire layout. Keep unsupported native 3D/game-launch features clearly absent in browser workflows; browser Save still requires export for durable handoff. [S7, S8]

## Original validation plan

The following table is the original audit's proposed validation inventory. It is retained to distinguish the broad usability questions from the focused implementation checks and actual surface observations; it is not a claim of measured task-completion rates or full accessibility coverage.

| ID | Narrow task/check | Observe | Related findings |
| --- | --- | --- | --- |
| V-01 | Inspect a selected entity in a representative small and larger entity list; then select the same entity from the viewport. | Can users locate its values/actions without losing the list or manually hunting below it? Does selection reveal avoid stealing focus? | EUI-004, EUI-008 |
| V-02 | Open an entity and two prefabs with several components, including custom/physics fields; expand sections at 100%, 150%, and 200% DPI in normal and narrow docks. | Actual label/control clipping, useful image size, repeated headings, whether collapse retains context, keyboard access, and light/dark error/source contrast. Do not infer contrast from source colors. | EUI-003, EUI-005, EUI-009, EUI-012 |
| V-03 | Edit Transform without Apply, edit/apply Mesh, return; try Save/close/reload with pending values and one invalid value. | Whether every edited-looking value has an explicit lifecycle and only the intended draft is discarded. Check files only in a disposable copy. | EUI-001, EUI-013, EUI-017 |
| V-04 | Change one inherited field, save, then change another field in the prefab; reset the local field. | Only intentional overrides are saved; unchanged fields continue to inherit; the reset destination is predictable. Include gizmo-only translation and explicit empty string cases. | EUI-002, EUI-006 |
| V-05 | Ask a user unfamiliar with the editor to create a scene, add an entity/component, duplicate it, place a mesh, and align an existing camera. | First chosen route, distinction between panel/document/object creation, and whether camera/drop side effects are understood before acting. | EUI-010–012, EUI-018 |
| V-06 | Author a parent/child relation and select an included entity; switch to another asset workspace. | Parent/local-space understanding, read-only discoverability, and active-scene awareness. Do not add drag-reparent just to match a reference editor. | EUI-007–008 |
| V-07 | Choose a layer target, hide another layer, paint, change guide size, and choose a preview/build action. | Can the user state what changes the map, the guide, the saved project, and the running player? Is blocked-state information available without guesswork? | EUI-014–016 |

No keyboard-only, screen-reader, color-vision, touch, or cross-platform usability claim is established by this source audit. ImGui control presence does not itself establish accessibility. Browser 2D and native 3D should be assessed separately; an unavailable feature is not automatically a parity defect.

## Repository evidence index

Links are relative to this document; line ranges identify the reviewed snapshot and symbols remain useful if nearby lines move.

- **S1 — Workspace:** [`editor/main.cpp`, `Workspace::draw`, `draw_region`, panel defaults, approximately lines 89–284](../editor/main.cpp#L89); [`Editor::draw`, approximately 344–367](../editor/main.cpp#L344); [ImGui settings, approximately 2058](../editor/main.cpp#L2058). Dock behavior and session-only reset: [guide, Arrange the editor](../editor/README.md#arrange-the-editor).
- **S2 — Context/routing:** [`main.cpp`, `scene_context`, `draw_panel`, approximately 373–432](../editor/main.cpp#L373); [`draw_scenes`, approximately 654–730](../editor/main.cpp#L654).
- **S3 — Object navigation/actions:** [`scene_preview.cpp`, `draw_add_object`, approximately 681–705](../editor/scene_preview.cpp#L681); [`draw_objects`, approximately 1451–1516](../editor/scene_preview.cpp#L1451).
- **S4 — Generic component editor:** [`scene_preview.cpp`, `draw_add_component`, approximately 717–832](../editor/scene_preview.cpp#L717); [`draw_object`, approximately 835–1018](../editor/scene_preview.cpp#L835).
- **S5 — Typed 3D editor:** [`three_d_preview.cpp`, `Inspector`, approximately 169–177](../editor/three_d_preview.cpp#L169); [`commit_three_d`, approximately 645–666](../editor/three_d_preview.cpp#L645); [`draw_three_d_inspector`, approximately 724–874](../editor/three_d_preview.cpp#L724); [`invalidate`, approximately 588–599](../editor/three_d_preview.cpp#L588).
- **S6 — Dirty/save/history/revert scope:** [`scene_preview.cpp`, `dirty`, approximately 390–395](../editor/scene_preview.cpp#L390); [`main.cpp`, `file_target`/`save_all_files`, approximately 800–827](../editor/main.cpp#L800); [`draw_header`, approximately 983–1031 and 1199–1251](../editor/main.cpp#L983); [`scene_preview.hpp`, edit revision transaction, approximately 151–164](../editor/scene_preview.hpp#L151).
- **S7 — Playback/live/browser boundary:** [`main.cpp`, `draw_live`, approximately 778–787](../editor/main.cpp#L778); [launch menu/tooltips, approximately 1135–1188](../editor/main.cpp#L1135); [`start_game`, approximately 1308–1312](../editor/main.cpp#L1308). [Guide, Playtest and build](../editor/README.md#playtest-and-build), [Author a 3D scene](../editor/README.md#author-a-3d-scene), and [Run the browser editor](../editor/README.md#run-the-browser-editor).
- **S8 — Documented authoring contract/defaults:** [guide, Entities, components, and prefabs](../editor/README.md#entities-components-and-prefabs); [Author a scene without running the game](../editor/README.md#author-a-scene-without-running-the-game); [`scene_preview.cpp`, `field_default`, approximately 192–214](../editor/scene_preview.cpp#L192).
- **S9 — Existing staged material/import pattern:** [`three_d_documents.cpp`, `draw_material`, approximately 69–110](../editor/three_d_documents.cpp#L69); [import/new material, approximately 113–198](../editor/three_d_documents.cpp#L113).
- **S10 — Native value serialization/viewport:** [`three_d_preview.cpp`, `fields_of`, approximately 106–118](../editor/three_d_preview.cpp#L106); [`draw_three_d`, approximately 877–985](../editor/three_d_preview.cpp#L877); [`Impl::canvas`, approximately 475–580](../editor/three_d_preview.cpp#L475).
- **S11 — Available fields and relationships:** [`libs/world/three_d_components.hpp`, Transform3D/Parent3D and Sprite3D/Ui3D](../libs/world/three_d_components.hpp#L7); [`editor/scene_metadata.hpp`, registry-driven types/default enum-choice integration](../editor/scene_metadata.hpp#L32).
- **S12 — 2D toolbar/options/layer controls:** [`scene_preview.cpp`, `draw_viewport`, approximately 1310–1448](../editor/scene_preview.cpp#L1310); [`draw_layers`, approximately 1966–2018](../editor/scene_preview.cpp#L1966).
- **S13 — Creation/close dialogs:** [`main.cpp`, `draw_new_asset`, approximately 563–612](../editor/main.cpp#L563); [`draw_scenes` dirty close logic, approximately 682–710](../editor/main.cpp#L682); [File creation menu, approximately 1008–1030](../editor/main.cpp#L1008).
- **S14 — Contextual file actions/safety:** [`documents.cpp`, `draw_file_actions`/`draw_file_operation`, approximately 1172–1217](../editor/documents.cpp#L1172); [deletion protections, approximately 1244–1267](../editor/documents.cpp#L1244).
- **S15 — Creation position/camera scope:** [`three_d_preview.cpp`, `place_three_d`, approximately 669–721](../editor/three_d_preview.cpp#L669); [`scene_canvas.cpp`, 2D sprite-drop positioning, approximately 231–237](../editor/scene_canvas.cpp#L231); [2D selection/navigation, approximately 274–359](../editor/scene_canvas.cpp#L274).
- **S16 — Layer row behavior:** [`tile_preview.cpp`, `draw_layers`, approximately 70–80](../editor/tile_preview.cpp#L70); [`scene_preview.cpp`, Order editor, approximately 1999–2016](../editor/scene_preview.cpp#L1999).
- **S17 — Saved rendering menu:** [`main.cpp`, File → Project Rendering, approximately 1032–1089](../editor/main.cpp#L1032).
- **S18 — Rename and dialog conventions:** [`scene_preview.cpp`, `draw_rename`, approximately 643–648](../editor/scene_preview.cpp#L643); [`main.cpp`, `draw_project_rename`, approximately 937–972](../editor/main.cpp#L937); [`scene_preview.cpp`, New map layer popup, approximately 1972–1991](../editor/scene_preview.cpp#L1972).

## External comparison: conventions, Deki evidence, and proportional adoption

This comparison uses primary official documentation and Deki editor source researched in parallel for this review. Deki screenshots were inspected as images in that reference investigation; their visible appearance is distinguished below from documented/programmed behavior. No reference editor was run and no comparative task performance was measured. “Familiar” here means documented across these products, not proven universally intuitive.

**Deki evidence version:** published guides identify **0.50.1**. Source links are pinned to **`6adad648eb5466cdec284ce216869bfea57c2bc2`**. The official screenshots are not revision-pinned; they need not represent that exact source revision. Godot's stable and Blender's latest documentation URLs are mutable. These are pattern references, not promises of identical current behavior on every platform.

### Reference-to-finding map

| Pattern and primary evidence | Connection to this editor | Proportionate recommendation and caution |
| --- | --- | --- |
| **One clear selected inspector target.** Deki's [Getting started: Look around / Change something](https://dekiengine.github.io/docs/guide-getting-started.html) maps Hierarchy to objects, Scene View to manipulation, and Inspector to selected-object values. The [official layout image](https://dekiengine.github.io/docs/gs-editor.png) visibly highlights Hello and labels its inspector Root / Hello. [Godot Inspector](https://docs.godotengine.org/en/stable/tutorials/editor/inspector_dock.html) and [Unreal Details](https://dev.epicgames.com/documentation/en-us/unreal-engine/unreal-editor-interface#detailspanel) document selection-following properties. | EUI-004/EUI-008: selection is shared here too, but the selected details follow the entire entity list and scene context can remain active behind another asset workspace. [S2–S4] | Keep selection synchronization; add a persistent object/scene header and separate scrolling. This does **not** justify a compulsory extra dock, multi-selection system, or always-visible long breadcrumb. |
| **Hierarchy expansion is distinct from selecting an object.** Deki [HierarchyPanel.cpp 627–642](https://github.com/dekiengine/deki-editor/blob/6adad648eb5466cdec284ce216869bfea57c2bc2/src/panels/HierarchyPanel.cpp#L627-L642) uses arrow-opening tree semantics; [799–890](https://github.com/dekiengine/deki-editor/blob/6adad648eb5466cdec284ce216869bfea57c2bc2/src/panels/HierarchyPanel.cpp#L799-L890) defines keyboard expansion and selection handling. [Unreal Outliner](https://dev.epicgames.com/documentation/en-us/unreal-engine/outliner-in-unreal-engine#outlineractions) describes selection, contextual actions, attachment, and F-based framing. | EUI-007: Parent3D is a real relationship, but this editor's entity navigation is flat. Prefab expansion is not parent/child hierarchy. [S3, S11] | If a Parent3D tree is introduced, separate arrow/disclosure from selection and keep keyboard navigation clear. Preserve existing F framing. Do not copy multi-selection/reparenting without defining local/world transform and protection rules. |
| **Stable component headers with reversible disclosure.** The [Deki BOB inspector image](https://dekiengine.github.io/docs/gs-bob-inspector.png) shows a chevron component header and aligned fields. Deki [ComponentManager.cpp 383–412](https://github.com/dekiengine/deki-editor/blob/6adad648eb5466cdec284ce216869bfea57c2bc2/src/panels/inspector/ComponentManager.cpp#L383-L412) programs default-open component sections. [Blender panel documentation](https://docs.blender.org/manual/en/latest/interface/window_system/tabs_panels.html#collapsing-and-expanding) describes persistent headers and right/down triangles; Godot groups related properties in expandable sections. | EUI-003/EUI-005: ordinary components cannot collapse, most native sections start open, and native/generic component blocks are split. [S4–S5] | One named collapsible component section fits ImGui well. Borrow the stable header, not a rule that every component must default open: that could reproduce today's expanded-state scroll problem. Keep pending/error/source summaries in the header. |
| **Search and disclosure form one contract.** Deki [InspectorPanel.cpp 764–800](https://github.com/dekiengine/deki-editor/blob/6adad648eb5466cdec284ce216869bfea57c2bc2/src/panels/InspectorPanel.cpp#L764-L800) filters component/property names and reports no results. [ComponentManager.cpp 264–278](https://github.com/dekiengine/deki-editor/blob/6adad648eb5466cdec284ce216869bfea57c2bc2/src/panels/inspector/ComponentManager.cpp#L264-L278) and [368–408](https://github.com/dekiengine/deki-editor/blob/6adad648eb5466cdec284ce216869bfea57c2bc2/src/panels/inspector/ComponentManager.cpp#L368-L408) force matching sections open during filtering and restore earlier state afterwards. [Godot Inspector](https://docs.godotengine.org/en/stable/tutorials/editor/inspector_dock.html) supplies filtering and Expand All/Collapse All/Expand Non-Default. | EUI-005/EUI-012: an expanded custom-component inspector can be long; simply collapsing it makes fields harder to find. [S4–S5] | After consistent component ownership, consider a single property/component filter with explicit no-results state, temporary reveal of matches, and restoration when cleared. This is a bounded enhancement, not evidence that current users need a command palette. Hiding unmatched context can be confusing; show that filtering is active. |
| **Inline fields with deliberate undo boundaries.** The Deki guide edits Text in place; [PropertyEditorFactory.cpp 565–628](https://github.com/dekiengine/deki-editor/blob/6adad648eb5466cdec284ce216869bfea57c2bc2/src/panels/inspector/PropertyEditorFactory.cpp#L565-L628) updates string editing and creates an undo command when editing finishes. Godot documents direct typing, numeric dragging, descriptions, and a revert indicator. | EUI-001/EUI-012: this editor mixes immediate pickers, popup Set, Enter-to-apply, and native component drafts. [S4–S6, S16] | Inline editing can reduce modal travel, but adopt it only with validation and undo coalescing. Deki source shows an implementation boundary, not measured responsiveness or proof that this editor should apply asset changes continuously. |
| **Saved state and defaults are different recovery destinations.** Deki [PropertyEditorFactory.cpp 400–434](https://github.com/dekiengine/deki-editor/blob/6adad648eb5466cdec284ce216869bfea57c2bc2/src/panels/inspector/PropertyEditorFactory.cpp#L400-L434) distinguishes Revert to Saved and Reset to Default with availability/undo handling. Godot's Inspector documents visible revert indicators. | EUI-001/EUI-002/EUI-006: this editor additionally has prefab inheritance; Restore draft, remove local override, and Revert file must remain different operations. [S4–S6, S8] | Adopt explicit destinations and nearby recovery actions, not Deki's terms verbatim. Here **Use prefab value**, **Use component default**, **Discard edits**, and **Revert file** describe different scope. Neither Deki nor a general revert icon replaces this engine's sparse-override rules. |
| **Scoped object/component/property actions.** Deki [HierarchyPanel.cpp 907–1000](https://github.com/dekiengine/deki-editor/blob/6adad648eb5466cdec284ce216869bfea57c2bc2/src/panels/HierarchyPanel.cpp#L907-L1000) programs object Rename/Create Child/Duplicate/Copy/Paste/Delete with availability rules. [ComponentManager.cpp 409–452](https://github.com/dekiengine/deki-editor/blob/6adad648eb5466cdec284ce216869bfea57c2bc2/src/panels/inspector/ComponentManager.cpp#L409-L452) and [516–527](https://github.com/dekiengine/deki-editor/blob/6adad648eb5466cdec284ce216869bfea57c2bc2/src/panels/inspector/ComponentManager.cpp#L516-L527) define component actions and an EDIT link to source. Unreal documents actor context menus in Outliner and viewport. | EUI-003/EUI-010/EUI-017: component actions live separately from native field controls, object actions are below the list, and duplicate failure feedback is detached. [S3–S5] | A component header action menu and entity-row menu are small fits. Retain a visible entry point; right-click alone is insufficient, and viewport right-click/drag already has paint/orbit meanings here. Deki's EDIT opens source: it is not precedent for hiding routine value editing behind an Edit mode. |
| **Searchable, explanatory creation.** The [Deki Add Component image](https://dekiengine.github.io/docs/gs-add-component.png) visibly shows search, a GAME category, Bob, and a behavior description. [Godot Nodes and Scenes](https://docs.godotengine.org/en/stable/getting_started/step_by_step/nodes_and_scenes.html#creating-your-first-scene) documents a named Add Child Node entry point and searchable creation dialog. | EUI-010/EUI-012: this editor enumerates available Add Component types in a combo without filtering or descriptions. Registry extensibility can make that list long, but actual list-size friction is not measured. [S4, S11] | Keep an obvious Add Component button; add a filter once useful at realistic registry sizes and show descriptions only where trustworthy metadata exists. Retain browsable names/categories; search alone fails users who do not know terminology. Do not invent descriptions or introduce a new registry schema solely for visual parity. |
| **Exceptions to selection/persistence are explicit.** Deki [InspectorPanel.cpp 273–285](https://github.com/dekiengine/deki-editor/blob/6adad648eb5466cdec284ce216869bfea57c2bc2/src/panels/InspectorPanel.cpp#L273-L285) programs PIN target capture, and [536–541](https://github.com/dekiengine/deki-editor/blob/6adad648eb5466cdec284ce216869bfea57c2bc2/src/panels/InspectorPanel.cpp#L536-L541) displays Play Mode — Changes won't persist. [Blender Properties](https://docs.blender.org/manual/en/latest/editors/properties_editor.html#header) and Unreal Details document pin/lock behavior. | EUI-008/EUI-014: authoring context can remain behind another workspace, and Live already correctly labels temporary changes. [S2, S7] | Preserve/improve persistent target and temporary-state labels first. Pinning is optional future complexity, not a quick fix for stale context; a hidden pin can make selection appear broken. Do not implement pinning to compensate for an inspector that is simply offscreen. |

### Principles and differences that should constrain adoption

- **Retain essentials, disclose secondary detail, keep expansion reversible.** Microsoft's [Progressive Disclosure Controls guidance](https://learn.microsoft.com/en-us/windows/win32/uxguide/ctrl-progressive-disclosure-controls) explicitly cautions about discoverability and layout stability. It is a legacy Windows 7 guide, useful for principles rather than styling. Unreal's [Advanced Categories documentation](https://dev.epicgames.com/documentation/en-us/unreal-engine/reordering-and-hiding-properties-in-details-panel-customizations-in-unreal-engine#advancedcategories) offers a concrete common/advanced split. These support EUI-003/EUI-005/EUI-009, not hiding all creation controls or making missing reflected fields inaccessible.
- **Disclosure has a state and keyboard interaction, not merely a triangle.** The [W3C APG Disclosure Pattern](https://www.w3.org/WAI/ARIA/apg/patterns/disclosure/) describes a button, controlled content, expanded/collapsed state and keyboard activation. It is a useful checklist, not evidence that an ImGui canvas exposes ARIA semantics. Its Enter/Space guidance and the legacy Microsoft guide's different Enter advice are context-dependent; test actual native/browser widget behavior rather than declaring one universal key rule.
- **Different products solve search differently.** [Blender Properties Display Filter](https://docs.blender.org/manual/en/latest/editors/properties_editor.html#header) grays unmatched properties and highlights/activates matches rather than simply hiding every nonmatch. Deki's temporary forced-open sections are a closer fit to a small component inspector. Preserve context and empty-state clarity whichever approach is chosen; do not combine all mechanisms.
- **Do not copy surprising reference behavior.** Deki's inspected [hierarchy interaction code](https://github.com/dekiengine/deki-editor/blob/6adad648eb5466cdec284ce216869bfea57c2bc2/src/panels/HierarchyPanel.cpp#L799-L890) assigns ordinary-object double-click to rename but instance double-click to opening its source scene. That type-dependent meaning is not an intuitive universal to reproduce. Prefer an explicit Rename key/Open source action here, particularly because rename is project-wide and saves files.
- **Source is not a usability endorsement.** Deki's inspected object menu uses `ActionTargets(obj)` for Duplicate/Delete but `GetSelectedObjects()` for Copy. That establishes differing programmed target selection, not an observed Deki user-facing bug. This editor should define a single clear right-click target rule before adding multiple-selection actions, rather than borrowing a menu's appearance and inheriting ambiguous scope.
- **Adopt a principle, not another editor's scale.** Unreal's multi-Outliner infrastructure, Blender's full Properties tabs/pinning system, and Deki's multi-selection features are not prerequisites for a lightweight 32blit editor. The best-supported fits are named target identity, independent navigation/properties scrolling, one complete component editor, stable collapsible headers, honest value sources, inline routine fields, scoped actions, and explicit temporary/pending state. The recommendations require no copied assets or upstream code.

### Comparison limits

The Deki comparison establishes visible selection/header/field/popup arrangements and source-backed behavior only. It does not establish animation quality, keyboard-only usability, accessibility, error recovery reliability or performance, nor which patterns SDK users prefer. The implementation status above does not turn these comparison limits into observed usability results.
