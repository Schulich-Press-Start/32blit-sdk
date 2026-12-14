#!/usr/bin/env python3
"""Prepare the official examples checkout for this SDK's bounded particle API."""

import argparse
import hashlib
import os
from pathlib import Path
import stat
import sys
import tempfile

UPSTREAM_REVISION = "1428fdf78214bcfaeaccbc40eefce25d0d8c8a1d"
UPSTREAM_PARTICLE_SHA256 = "7e197295a746d34b7daeb22486f52a177c398ca885db35a3c7824f0ee3aa9e50"


def normalized_source(path):
    return path.read_bytes().decode("utf-8-sig").replace("\r\n", "\n").replace("\r", "\n").encode("utf-8")


def prepare_examples(root):
    root = root.resolve(strict=True)
    source = root / "particle" / "particle.cpp"
    if not source.is_file():
        raise RuntimeError(f"Expected an official 32blit-examples checkout at {root}: particle/particle.cpp is missing.")
    try:
        source.resolve(strict=True).relative_to(root)
    except ValueError:
        raise RuntimeError("Refusing a particle example symlink outside the examples checkout.") from None

    migration = Path(__file__).resolve().parent / "example-migrations" / "particle-1428fdf.cpp"
    replacement = normalized_source(migration)
    current = normalized_source(source)
    digest = hashlib.sha256(current).hexdigest()
    if current == replacement:
        return False
    if digest != UPSTREAM_PARTICLE_SHA256:
        raise RuntimeError(
            f"Refusing to overwrite {source}: unrecognized particle source SHA256 {digest}. "
            f"This SDK migration targets 32blit-examples {UPSTREAM_REVISION} "
            f"(normalized source SHA256 {UPSTREAM_PARTICLE_SHA256}). "
            "Use that revision, or review the upstream changes and refresh the versioned migration explicitly. "
            "No example files were changed."
        )

    # Replace only the identified caller. A failed write never leaves a half-migrated source.
    descriptor, temporary = tempfile.mkstemp(prefix=".particle-api-", suffix=".cpp", dir=source.parent)
    try:
        with os.fdopen(descriptor, "wb") as output:
            output.write(replacement)
        os.chmod(temporary, stat.S_IMODE(source.stat().st_mode))
        os.replace(temporary, source)
    finally:
        if os.path.exists(temporary):
            os.unlink(temporary)
    return True


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("examples", type=Path, help="Path to the official 32blit-examples checkout")
    args = parser.parse_args()
    try:
        changed = prepare_examples(args.examples)
    except (OSError, UnicodeError, RuntimeError) as error:
        parser.exit(1, f"prepare_examples: {error}\n")
    print("Prepared bounded particle example." if changed else "Particle example is already prepared.")


if __name__ == "__main__":
    main()
