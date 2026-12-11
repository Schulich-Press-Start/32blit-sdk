#!/usr/bin/env python3
"""Tests for tools/agent_check.py. Run: python tools/agent_check_test.py"""
import contextlib
import io
import json
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import agent_check  # noqa: E402


def git(root, *args):
    subprocess.run(["git", "-c", "user.name=test", "-c", "user.email=test@example.invalid", "-c", "core.autocrlf=false",
                    *args], cwd=root, check=True, capture_output=True)


def write(root, path, text):
    target = Path(root) / path
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_bytes(text.encode("utf-8"))


def run(root, *args):
    out = io.StringIO()
    with contextlib.redirect_stdout(out):
        status = agent_check.main(["--repo", str(root), "--no-tests", *args])
    return status, out.getvalue()


class LineRules(unittest.TestCase):
    def test_trailing_comment_ignores_comments_inside_literals(self):
        self.assertTrue(agent_check.trailing_comment("x = 1; // why"))
        self.assertTrue(agent_check.trailing_comment("int n = 1'000; /* why */"))
        self.assertFalse(agent_check.trailing_comment("  /// @brief Own line."))
        self.assertFalse(agent_check.trailing_comment('open("http://example.invalid/a");'))
        self.assertFalse(agent_check.trailing_comment('auto s = R"(a // b)";'))

    def test_lambda_detection_skips_arrays_and_bindings(self):
        self.assertTrue(agent_check.has_lambda("std::sort(a, b, [](int x, int y) { return x < y; });"))
        self.assertTrue(agent_check.has_lambda("auto walkable = [&](blit::Point cell) {"))
        self.assertFalse(agent_check.has_lambda("constexpr int table[]{1, 2};"))
        self.assertFalse(agent_check.has_lambda("auto [x, y] = cell;"))


class ChangedTree(unittest.TestCase):
    def setUp(self):
        self.root = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.root, ignore_errors=True)
        git(self.root, "init", "-q")
        write(self.root, "examples/game/game.cpp", "".join(f"int value{i} = {i};\n" for i in range(60)))
        write(self.root, "libs/world/registry.cpp", "SDK_COMPONENT(Door, scene);\n")
        write(self.root, "examples/game/registry.json", json.dumps({"version": 1, "components": {"Door": {"scene": "path"}}}))
        git(self.root, "add", "-A")
        git(self.root, "commit", "-q", "-m", "base")

    def test_clean_tree_passes(self):
        status, output = run(self.root)
        self.assertEqual(status, 0)
        self.assertIn("no changes", output)

    def test_reports_each_failure_mode_in_a_bad_change(self):
        write(self.root, "examples/game/game.cpp",
              "void update(uint32_t time) {\n"
              "  each([](int e) { step(e); });\n"
              "  speed += 2; // faster\n"
              "}\n")
        write(self.root, "libs/world/registry.cpp", "SDK_COMPONENT(Door, scene, arrival);\n")
        write(self.root, "docs/notes.md", "Build output lives in " + "C:" + "/Users/" + "alice/build\n")
        status, output = run(self.root)
        self.assertEqual(status, 1)
        self.assertIn("examples/game/game.cpp: [content-loss]", output)
        self.assertIn("examples/game/game.cpp:2: [student-lambda]", output)
        self.assertIn("examples/game/game.cpp:3: [trailing-comment]", output)
        self.assertIn("docs/notes.md:1: [hygiene]", output)
        self.assertIn("SDK_COMPONENT changed but no registry.json changed", output)
        self.assertIn("Door lacks fields from SDK_COMPONENT: arrival", output)

    def test_commit_mode_checks_the_committed_change(self):
        write(self.root, "examples/game/game.cpp", "int kept = 0;\n")
        git(self.root, "commit", "-q", "-am", "truncate")
        status, output = run(self.root, "--commit", "HEAD")
        self.assertEqual(status, 0)
        self.assertIn("60 lines removed and only 1 added", output)

    def test_lines_moved_to_another_file_are_not_lost(self):
        write(self.root, "examples/game/game.cpp", "int value0 = 0;\n")
        write(self.root, "examples/game/values.cpp", "".join(f"int value{i} = {i};\n" for i in range(1, 60)))
        status, output = run(self.root)
        self.assertEqual(status, 0)
        self.assertNotIn("[content-loss]", output)

    def test_lines_found_nowhere_in_the_change_are_still_lost(self):
        write(self.root, "examples/game/game.cpp", "int value0 = 0;\n")
        write(self.root, "examples/game/values.cpp", "".join(f"int value{i} = {i};\n" for i in range(1, 11)))
        status, output = run(self.root)
        self.assertIn("examples/game/game.cpp: [content-loss] 49 lines removed (10 more moved to other files)", output)

    def test_member_definitions_moved_out_of_a_class_are_not_lost(self):
        write(self.root, "examples/game/hud.hpp",
              "struct Hud {\n" + "".join(f"  int f{i}() {{ return {i}; }}\n" for i in range(50)) + "};\n")
        git(self.root, "add", "-A")
        git(self.root, "commit", "-q", "-m", "hud")
        write(self.root, "examples/game/hud.hpp", "struct Hud {\n" + "".join(f"  int f{i}();\n" for i in range(50)) + "};\n")
        write(self.root, "examples/game/hud.cpp", "".join(f"int Hud::f{i}() {{ return {i}; }}\n" for i in range(50)))
        status, output = run(self.root)
        self.assertNotIn("[content-loss]", output)


if __name__ == "__main__":
    unittest.main()
