#!/usr/bin/env python3
"""Validate the device performance records in this directory.

Run from the repository root:  python3 tools/three-d-checks/audit_records.py

Every record here is evidence: PLAN and docs/3DPerformance.md quote its numbers.
The failure mode this catches is a record that stayed internally inconsistent
after an edit - a derived percentage that no longer matches its samples, a
comparison that silently changed one more option than it claimed, a duplicate
configuration row, or a per-triangle figure that does not divide out. Records
are edited far more often than they are re-derived, so the checks live with the
data.
"""

from __future__ import annotations

import json
import re
import sys
from pathlib import Path

# Configuration axes that identify one measurement. A record may carry a subset;
# any axis it does carry on a sample must also be pinned by a pair that wants to
# resolve that sample uniquely.
AXES = (
    "fixture", "copies", "frames", "lights", "moving_camera", "textured",
    "lighting", "vertex_colors", "double_sided", "filter", "mapping",
    "render_size", "bands", "lanes", "guard_band", "mesh", "copies_of_mesh",
    "directional_light", "shadows", "texture", "meshes", "instances",
    "instance_capacity", "render_call", "drawn", "texture_uploads",
    "texture_upload_bytes", "depth_capture", "depth_copy_bytes",
    "shift_z", "shift_from", "shifted_instances",
    "occluder_z", "billboards", "billboard_mode", "billboard_blend", "billboard_lit",
    "billboard_hidden", "billboard_size", "billboard_triangles",
    "ropes", "rope_radius", "rope_single", "rope_match", "rope_triangles",
    "sync", "rooms", "portals", "walls", "visibility", "room_far_plane",
    "face_centroid_guard", "vertices", "faces", "bones", "blend", "render",
    "bounds_from_measured_box",
    "colliders", "triggers", "movers", "bounds_reject",
)

REQUIRED_TOP_LEVEL = ("record_format", "experiment", "question", "scope", "device")

TOLERANCE = 0.11  # percentages are stored rounded to one decimal


def check_file(path: Path) -> list[str]:
    problems: list[str] = []
    raw = path.read_bytes()
    if b"\r\n" in raw:
        problems.append("file contains CRLF line endings")
    if not raw.endswith(b"\n"):
        problems.append("file does not end with a newline")

    try:
        record = json.loads(raw)
    except json.JSONDecodeError as error:
        return [f"invalid JSON: {error}"]

    samples = record.get("samples")
    if not isinstance(samples, list):
        print(f"{path.name}: no samples array (older record schema), skipped")
        return []
    if not samples:
        problems.append("samples array is empty")
        return problems
    for key in REQUIRED_TOP_LEVEL:
        if key not in record:
            problems.append(f"missing top-level field {key!r}")

    # 1. One row per configuration. Samples may share a checksum only when a
    #    record proves the two configurations are pixel-identical.
    axes_on_samples = [axis for axis in AXES if any(axis in s for s in samples)]
    keys = [tuple(json.dumps(s.get(axis), sort_keys=True) for axis in axes_on_samples)
            for s in samples]
    duplicates = {key for key in keys if keys.count(key) > 1}
    if duplicates:
        problems.append(f"{len(duplicates)} duplicated configuration row(s) over {axes_on_samples}")

    checksums = {s.get("checksum") for s in samples}
    missing_checksum = sum(1 for s in samples if not s.get("checksum"))
    if missing_checksum:
        problems.append(f"{missing_checksum} sample(s) without a checksum")

    # 2. Per-triangle figures must divide out of the sample they belong to.
    for sample in samples:
        total = sample.get("process_cpu_median_us")
        triangles = sample.get("submitted_triangles")
        per_triangle = sample.get("process_cpu_us_per_triangle")
        if total is not None and triangles and per_triangle is not None:
            expected = round(total / triangles, 2)
            if abs(per_triangle - expected) > 0.011:
                problems.append(
                    f"{sample.get('checksum')}: process_cpu_us_per_triangle {per_triangle} "
                    f"!= {total} / {triangles} = {expected}")

    # 3. Derived comparisons must resolve to exactly one row each side and
    #    recompute to the stored percentages. Resolution goes config -> row, then
    #    asserts that row's checksum, because two configurations may be proved
    #    pixel-identical and therefore legitimately share a checksum.
    derived = record.get("derived") or {}
    for name, pair in derived.items():
        base, compared = pair.get("base"), pair.get("compared")
        if not base or not compared:
            problems.append(f"derived {name}: missing base/compared checksum")
            continue

        rows: dict[str, dict] = {}
        for side, config_key, want_checksum in (("base", "base_config", base),
                                                ("compared", "compared_config", compared)):
            config = pair.get(config_key)
            if config is None:
                problems.append(
                    f"derived {name}: {config_key} missing; every comparison must name "
                    "the options it compared, because a checksum can be shared by two "
                    "configurations that were proved pixel-identical")
                continue
            matches = [s for s in samples if all(s.get(k) == v for k, v in config.items())]
            if len(matches) != 1:
                problems.append(
                    f"derived {name}: {config_key} resolves to {len(matches)} rows, expected 1")
                continue
            if matches[0].get("checksum") != want_checksum:
                problems.append(
                    f"derived {name}: {config_key} selects {matches[0].get('checksum')} "
                    f"but the pair records {want_checksum}")
                continue
            rows[side] = matches[0]
        if len(rows) != 2:
            continue

        pixels = pair.get("pixels_changed")
        if pixels is not None and pixels != (base != compared):
            problems.append(f"derived {name}: pixels_changed disagrees with its checksums")

        # A comparison is only meaningful if it changed the options it claims to
        # have changed. Anything the two sides share is held constant, and the pair
        # is meaningless if they differ on nothing.
        if pair.get("base_config") == pair.get("compared_config"):
            problems.append(f"derived {name}: base_config and compared_config are identical")

        for field, suffix in (("wall_percent_higher", "wall_median_us"),
                              ("process_cpu_percent_higher", "process_cpu_median_us")):
            stored = pair.get(field)
            if stored is None:
                continue
            a, b = rows["base"].get(suffix), rows["compared"].get(suffix)
            if a is None or b is None:
                problems.append(f"derived {name}: samples lack {suffix}")
                continue
            actual = round(100.0 * (b - a) / a, 1)
            if abs(actual - stored) > TOLERANCE:
                problems.append(
                    f"derived {name}: {field} {stored} != {actual} "
                    f"({a} -> {b})")

    # 4. Aggregate blocks must agree with the sample rows they summarise.
    ladder = record.get("shading_ladder_process_cpu_us") or {}
    for group, rungs in ladder.items():
        if not isinstance(rungs, dict):
            continue
        # Group names carry the triangle count ("cubes_6144_triangles"), which is
        # what scopes the rung to the right fixture size.
        size = re.search(r"(\d+)_triangles", group)
        scope = [s for s in samples if size and s.get("submitted_triangles") == int(size.group(1))] or samples
        for rung, value in rungs.items():
            if not any(abs((s.get("process_cpu_median_us") or 0.0) - value) <= 0.6 for s in scope):
                problems.append(
                    f"shading_ladder[{group}].{rung} = {value} matches no sample "
                    "process_cpu_median_us at that triangle count")

    for key, value in (("timed_configurations", len(samples)),):
        if key in record and record[key] != value:
            problems.append(f"{key} = {record[key]} but there are {value} samples")

    print(f"{path.relative_to(Path(__file__).resolve().parent.parent.parent)}: "
          f"{len(samples)} samples, {len(checksums)} distinct checksums, "
          f"{len(derived)} derived comparisons")
    return problems


def main() -> int:
    here = Path(__file__).resolve().parent
    records = sorted(here.glob("*.json"))
    if not records:
        print("no records found", file=sys.stderr)
        return 1
    failed = False
    for path in records:
        problems = check_file(path)
        for problem in problems:
            print(f"  ERROR {problem}")
            failed = True
    if failed:
        print("audit: failures above")
        return 1
    print("audit: 0 errors")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
