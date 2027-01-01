#!/usr/bin/env python3
"""Check that building a project again compiles nothing, and that editing one source compiles only that source.

Build & Run in the editor is only quick while this holds. A CMake script that rewrites a source or header on every
configure, or a custom command with a missing output, breaks it without any error.
"""

import argparse
import os
from pathlib import Path
import re
import subprocess
import sys

OUTPUT_SUFFIXES = (".obj", ".o", ".pch", ".gch", ".lib", ".a", ".exe")


def outputs(build):
    """Return the modification time of every compiler, archiver and linker output below build."""
    found = {}
    for folder, children, files in os.walk(build):
        # Skip downloaded sources and CMake's own compiler checks, in CMakeFiles/<version>.
        children[:] = [child for child in children if not child.endswith(("-src", "-subbuild")) and not re.match(r"\d+\.\d+", child)]
        for name in files:
            if name.endswith(OUTPUT_SUFFIXES):
                path = Path(folder) / name
                found[path.relative_to(build).as_posix()] = path.stat().st_mtime_ns
    return found


def changed(before, after):
    return sorted(path for path, time in after.items() if before.get(path) != time)


def run(*command, cwd):
    result = subprocess.run([str(part) for part in command], cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            text=True, errors="replace")
    if result.returncode:
        raise SystemExit(f"{' '.join(map(str, command))} failed:\n{result.stdout}")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("project", type=Path, help="project folder with CMakePresets.json")
    parser.add_argument("--preset", required=True, help="configure preset")
    parser.add_argument("--build-dir", required=True, type=Path, help="build folder, relative to the project")
    parser.add_argument("--target", default="game")
    parser.add_argument("--source", default="game.cpp", help="source of the target to touch, relative to the project")
    parser.add_argument("--parallel", default="2")
    args = parser.parse_args()
    project = args.project.resolve(strict=True)
    build = project / args.build_dir

    def configure_and_build():
        run("cmake", "--preset", args.preset, "-B", build, cwd=project)
        run("cmake", "--build", build, "--config", "Debug", "--target", args.target, "--parallel", args.parallel, cwd=project)
        return outputs(build)

    first = configure_and_build()
    objects = [path for path in first if path.endswith((".obj", ".o"))]
    if not objects:
        raise SystemExit(f"No object files in {build}: this check would pass without checking anything.")
    print(f"First build: {len(objects)} objects.")

    second = configure_and_build()
    rebuilt = changed(first, second)
    if rebuilt:
        raise SystemExit("Nothing changed, but the second build wrote these files again:\n  " + "\n  ".join(rebuilt))
    print("Second build: nothing compiled or linked.")

    os.utime(project / args.source)
    rebuilt = [path for path in changed(second, configure_and_build()) if path.endswith((".obj", ".o"))]
    expected = Path(args.source).stem
    if len(rebuilt) != 1 or not Path(rebuilt[0]).name.startswith(expected + "."):
        raise SystemExit(f"Touching {args.source} should compile only that file; compiled: {rebuilt or 'nothing'}")
    print(f"After touching {args.source}: only {rebuilt[0]} compiled.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
