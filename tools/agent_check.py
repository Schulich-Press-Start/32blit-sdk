#!/usr/bin/env python3
"""Fast checks for a change to this repository, run before claiming a task is done.

Looks only at what changed (the working tree against HEAD by default) and runs the cheap,
scoped checks that apply to those files. Each check targets a mistake that earlier agent work
on the editor and SDK actually made; see AGENTS.md. Needs only Python 3.8+ and git.

    python tools/agent_check.py                    # everything changed since HEAD, untracked files included
    python tools/agent_check.py editor/foo.cpp     # only these paths (use this when other agents share the tree)
    python tools/agent_check.py --commit HEAD      # a commit you just made
    python tools/agent_check.py --base origin/master
    python tools/agent_check.py --all-lines editor/toolbar.hpp   # audit every line of a file

Exit status: 0 clean or warnings only, 1 errors (or warnings with --strict), 2 bad usage.
It never builds or runs tests; it prints the scoped ctest commands for the touched code instead.
"""
from __future__ import annotations

import argparse
import json
import os
import posixpath
import re
import shutil
import subprocess
import sys
import time
from collections import Counter, defaultdict
from dataclasses import dataclass, field
from pathlib import Path
from typing import Dict, Iterable, List, Optional, Set, Tuple

CPP_EXT = (".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx", ".inl")
HEADER_EXT = (".h", ".hh", ".hpp", ".hxx")
# Third-party or upstream trees that do not follow this repo's style rules.
VENDOR = ("32blit-stm32/", "3rd-party/", "_deps/", "vs/sdl/", "32blit-pico/")
# Files whose own text is made of the patterns they look for.
SELF = ("tools/agent_check.py", "tools/agent_check_test.py")
STUDENT = ("examples/", "templates/")
DOCS = ("docs/",)
SDK_RUNTIME = ("libs/", "32blit/", "examples/", "templates/")
PUBLIC_HEADERS = ("libs/", "32blit/engine/", "32blit/graphics/", "32blit/types/", "32blit/math/", "editor/")
TEST_BUILDS = {
    "editor/": ("build/editor-tests",
                "cmake -S editor -B build/editor-tests -DBLIT_EDITOR_TESTS=ON   (Windows: add -DSDL2_DIR, see docs/runbooks/editor-sdk.md)"),
    "libs/world/tests/": ("build/sdk-sdl", "cmake -S . -B build/sdk-sdl -DBLIT_WORLD_TESTS=ON"),
    "32blit-sdl/": ("build/sdk-sdl", "cmake -S . -B build/sdk-sdl -DBLIT_WORLD_TESTS=ON"),
    "libs/game_scene/tests/": ("build/three-d-release", "configure as in docs/runbooks/three-d.md section 5"),
    "libs/three_d/tests/": ("build/three-d-release", "configure as in docs/runbooks/three-d.md section 5"),
    "32blit-linux/tests/": ("build/linux-tests", "cmake -S . -B build/linux-tests -D32BLIT_LINUX=ON -DBLIT_LINUX_TESTS=ON"),
}
SOURCE_ROOTS = ("editor/", "libs/", "32blit/", "32blit-sdl/", "32blit-linux/")
# Editor files that implement the shared controls; everything else should call them.
SHARED_CONTROL_FILES = {"editor/toolbar.hpp", "editor/numeric_field.hpp", "editor/split_pane.hpp", "editor/asset_path_ui.hpp",
                        "editor/atlas_zoom.hpp", "editor/canvas_view.hpp", "editor/tabs.hpp", "editor/workspace.cpp",
                        "editor/workspace.hpp", "editor/edit_history.hpp", "editor/project_file_publication.hpp"}
# (pattern, advice, whether to search the raw line rather than the code with literals emptied)
SHARED_CONTROLS = [
    (re.compile(r"ImGui::(Drag|Input|Slider)(Float|Int|Double|Scalar)\w*\("),
     "raw ImGui number widget: use numeric_edit/numeric_pair (numeric_field.hpp), or slider_field (toolbar.hpp) for a "
     "bounded value that updates live", False),
    (re.compile(r"ImGui::SplitterBehavior\b"), "hand-made splitter: use split_pane (split_pane.hpp)", False),
    (re.compile(r"ImGui::Color(Edit|Picker)\d"), "raw colour widget: use color_edit_button (toolbar.hpp), which has Apply and Cancel", False),
    (re.compile(r"ImGui::BeginTabItem\("), "raw tab: use begin_tab (tabs.hpp)", False),
    (re.compile(r"ImGui::TabItemButton\("), "tab '+' button: use trailing_add_tab_button (toolbar.hpp)", False),
    (re.compile(r"ImGui::BeginPopupModal\(\s*\"(?:New|Create|Import|Add)\b"),
     "create-a-file modal: use NewFileDialog (asset_path_ui.hpp), which suggests the path, centres and validates", True),
    (re.compile(r"std::ofstream\b"), "file write: use publish_file / StagedFile / write_new_file (project_file_publication.hpp)", False),
    (re.compile(r"\b(undo|redo)\w*\.(push_back|emplace_back)\("), "undo stack: use push_history (edit_history.hpp) so the history limit is shared", False),
    (re.compile(r"\bMouseWheel\b"), "wheel zoom/pan: use CanvasView::wheel (canvas_view.hpp) or atlas_zoom_wheel (atlas_zoom.hpp)", False),
]
HYGIENE = [
    (re.compile(r"\b[A-Za-z]:[\\/]{1,2}Users[\\/]{1,2}([A-Za-z0-9._ -]+)"), "Windows user path"),
    (re.compile(r"(?<![\w.])/(?:home|Users)/([A-Za-z][\w.-]*)"), "home directory path"),
    (re.compile(r"\bAppData[\\/]{1,2}(?:Local|Roaming)\b"), "AppData path"),
    (re.compile(r"(?<![\w.])(\d{1,3})\.(\d{1,3})\.(\d{1,3})\.(\d{1,3})(?![\w.])"), "IPv4 address"),
    (re.compile(r"\b(ghp_[A-Za-z0-9]{20,}|github_pat_[A-Za-z0-9_]{20,}|sk-[A-Za-z0-9_-]{20,}|AKIA[0-9A-Z]{16}|xox[abprs]-[A-Za-z0-9-]{10,})"), "access token"),
    (re.compile(r"-----BEGIN [A-Z ]*PRIVATE KEY-----"), "private key"),
    (re.compile(r"(?i)\b(password|passwd|secret|api[_-]?key|auth[_-]?token)\b\s*[:=]\s*[\"'][^\"'\s]{6,}[\"']"), "credential"),
]
PLACEHOLDER_USERS = {"user", "username", "you", "yourname", "name", "me", "runner", "public", "shared", "default", "..."}
LAMBDA = re.compile(r"(?:^|[=(,{:?!]|\breturn\b|&&|\|\|)\s*\[[^\[\]]*\]\s*(?:\(|\{|mutable\b|->)")
ALLOC = re.compile(r"\bnew\s+[\w:]|\bmake_(unique|shared)\b|\.(push_back|emplace_back|insert|resize|reserve|append)\(|\bmalloc\(|"
                   r"\bfopen\(|std::[io]?fstream|\bjson::parse\(|std::to_string\(|std::ostringstream|"
                   r"\bstd::(vector|string|map|unordered_map|set|deque|list|function)\b[^;()]*\s\w+\s*[;({=]")
HOT_FUNCTION = re.compile(r"\b(render|draw\w*|update\w*|tick)\s*\(")
TEST_ASSERT = re.compile(r"\b(CHECK\w*|EXPECT_\w+|ASSERT_\w+|REQUIRE\w*|require\w*|expect\w*|assert\w*)\s*\(")
TAUTOLOGY = [re.compile(r"\b(CHECK|EXPECT_TRUE|ASSERT_TRUE)\(\s*true\s*\)"),
             re.compile(r"\b(?:EXPECT|ASSERT)_EQ\(\s*([^,()]+?)\s*,\s*\1\s*\)"),
             re.compile(r"\bCHECK\(\s*([^=()]+?)\s*==\s*\1\s*\)")]
UPDATE_INTERVAL = re.compile(r"(?<![\w.])0\.010?f\b")
COMPONENT = re.compile(r"\bSDK_COMPONENT\s*\(\s*(\w+)\s*((?:,\s*\w+\s*)*)\)\s*;", re.S)
METADATA = re.compile(r"\bblit_component_metadata\s*\(\s*(\S+)\s+(\S+)")


@dataclass
class Change:
    path: str
    status: str = "M"
    added: List[Tuple[int, str]] = field(default_factory=list)
    removed: List[str] = field(default_factory=list)
    binary: bool = False

    @property
    def deleted_count(self) -> int:
        return len(self.removed)


@dataclass
class Finding:
    severity: str
    check: str
    path: str
    line: int
    message: str

    def __str__(self) -> str:
        where = f"{self.path}:{self.line}" if self.line else self.path
        return f"{where}: [{self.check}] {self.message}"


class Repo:
    def __init__(self, root: Path, commit: Optional[str]):
        self.root = root
        self.commit = commit
        self._raw: Dict[str, Optional[bytes]] = {}
        self._text: Dict[str, Optional[str]] = {}
        self._context: Dict[str, Optional[str]] = {}

    def git(self, *args: str, check: bool = True) -> str:
        result = subprocess.run(["git", "-c", "core.quotepath=off", *args], cwd=self.root, capture_output=True)
        if check and result.returncode != 0:
            raise SystemExit("git " + " ".join(args) + " failed: " + result.stderr.decode("utf-8", "replace").strip())
        return result.stdout.decode("utf-8", "replace")

    def prefetch(self, paths: Iterable[str]) -> None:
        """In commit mode, reads the committed blobs of `paths` through one git process."""
        todo = [p for p in dict.fromkeys(paths) if p not in self._raw]
        if not self.commit or not todo:
            return
        request = "".join(f"{self.commit}:{p}\n" for p in todo).encode("utf-8")
        out = subprocess.run(["git", "cat-file", "--batch"], cwd=self.root, input=request, capture_output=True).stdout
        pos = 0
        for path in todo:
            end = out.index(b"\n", pos)
            header = out[pos:end].split()
            pos = end + 1
            if len(header) < 3 or header[-1] == b"missing":
                self._raw[path] = None
                continue
            size = int(header[2])
            self._raw[path] = out[pos:pos + size]
            pos += size + 1

    def raw(self, path: str) -> Optional[bytes]:
        """New bytes of a changed file: the committed blob in commit mode, else the working tree file."""
        if self.commit:
            self.prefetch([path])
            return self._raw[path]
        try:
            return (self.root / path).read_bytes()
        except OSError:
            return None

    @staticmethod
    def decode(data: Optional[bytes]) -> Optional[str]:
        if data is None or len(data) > 2_000_000 or b"\0" in data[:8000]:
            return None
        return data.decode("utf-8", "replace").replace("\r\n", "\n")

    def text(self, path: str) -> Optional[str]:
        """New content of a changed file, or None when it is missing, binary or larger than 2 MB."""
        if path not in self._text:
            self._text[path] = self.decode(self.raw(path))
        return self._text[path]

    def context(self, path: str) -> Optional[str]:
        """A file read for context (registries, CMake, includes): always the working tree copy."""
        if path not in self._context:
            try:
                self._context[path] = self.decode((self.root / path).read_bytes())
            except OSError:
                self._context[path] = None
        return self._context[path]


def parse_diff(text: str) -> List[Change]:
    changes: List[Change] = []
    current: Optional[Change] = None
    new_line = 0
    for line in text.split("\n"):
        line = line.rstrip("\r")
        if line.startswith("diff --git "):
            header = re.match(r'diff --git "?a/(.*?)"? "?b/(.*?)"?$', line)
            current = Change(path=header.group(2) if header else "")
            changes.append(current)
        elif current is None:
            continue
        elif line.startswith("new file mode"):
            current.status = "A"
        elif line.startswith("deleted file mode"):
            current.status = "D"
        elif line.startswith("rename to "):
            current.status = "R"
        elif line.startswith("Binary files "):
            current.binary = True
        elif line.startswith(("--- ", "+++ ")):
            continue
        elif line.startswith("@@"):
            match = re.match(r"@@ -\d+(?:,\d+)? \+(\d+)(?:,\d+)? @@", line)
            new_line = int(match.group(1)) if match else 0
        elif line.startswith("+"):
            current.added.append((new_line, line[1:]))
            new_line += 1
        elif line.startswith("-"):
            current.removed.append(line[1:])
    return [c for c in changes if c.path]


def collect(repo: Repo, paths: List[str], base: Optional[str], all_lines: bool) -> List[Change]:
    if all_lines:
        changes = []
        for path in dict.fromkeys(repo.git("ls-files", "--", *paths).splitlines()):
            content = repo.text(path)
            if content is not None:
                changes.append(Change(path=path, added=list(enumerate(content.split("\n"), 1))))
        return changes
    if repo.commit:
        parent = repo.git("rev-list", "--parents", "-n", "1", repo.commit).split()
        span = [parent[1], repo.commit] if len(parent) > 1 else ["4b825dc642cb6eb9a060e54bf8d69288fbee4904", repo.commit]
    else:
        has_head = repo.git("rev-parse", "--verify", "-q", "HEAD", check=False).strip()
        span = [base or "HEAD"] if (base or has_head) else ["--cached"]
    diff = repo.git("diff", "-U0", "--no-color", "--no-ext-diff", "-M", *span, "--", *paths)
    changes = parse_diff(diff)
    repo.prefetch(c.path for c in changes if c.status != "D" and not c.binary)
    if not repo.commit:
        for path in repo.git("ls-files", "--others", "--exclude-standard", "--", *paths).splitlines():
            content = repo.text(path)
            change = Change(path=path, status="A")
            if content is None:
                change.binary = True
            else:
                change.added = list(enumerate(content.split("\n"), 1))
                if change.added and change.added[-1][1] == "":
                    change.added.pop()
            changes.append(change)
    return changes


def literal_end(line: str, i: int) -> int:
    """If a string, character or raw string literal starts at `i`, the index just past it
    (len(line) when it runs past the line); otherwise -1."""
    n = len(line)
    c = line[i]
    if c == "R" and line.startswith('R"', i) and (i == 0 or not (line[i - 1].isalnum() or line[i - 1] == "_")):
        match = re.match(r'R"([^()\\ ]{0,16})\(', line[i:])
        if match:
            end = line.find(")" + match.group(1) + '"', i + match.end())
            return n if end < 0 else end + len(match.group(1)) + 2
    if c in "\"'":
        # A quote between two digits or letters is a digit separator (1'000) or part of a word.
        if c == "'" and 0 < i < n - 1 and line[i - 1].isalnum() and line[i + 1].isalnum():
            return -1
        j = i + 1
        while j < n and line[j] != c:
            j += 2 if line[j] == "\\" else 1
        return min(j + 1, n)
    return -1


def strip_code(line: str, in_block: bool = False) -> Tuple[str, bool]:
    """The code on a line with literals emptied and comments removed, and whether a /* comment
    is still open at the end of the line."""
    out = []
    i, n = 0, len(line)
    while i < n:
        if in_block:
            end = line.find("*/", i)
            if end < 0:
                return "".join(out), True
            i, in_block = end + 2, False
            out.append(" ")
        elif line.startswith("//", i):
            break
        elif line.startswith("/*", i):
            in_block, i = True, i + 2
        else:
            end = literal_end(line, i)
            if end >= 0:
                out.append('""')
                i = end
            else:
                out.append(line[i])
                i += 1
    return "".join(out), in_block


def trailing_comment(line: str) -> bool:
    """True when a comment follows code on the same line: `x = 1; // why` or `int y; /* why */`."""
    if line.lstrip().startswith(("//", "/*", "*")):
        return False
    i, n = 0, len(line)
    while i < n:
        if line.startswith("//", i) or line.startswith("/*", i):
            return bool(line[:i].strip())
        end = literal_end(line, i)
        i = end if end >= 0 else i + 1
    return False


QUALIFIED_CALL = re.compile(r"\b\w+::(?=~?\w+\s*\()")


def moved_key(line: str) -> str:
    """A line as compared across files by the content-loss check: stripped, and without the class qualifier that a
    member definition gains when it moves out of the class body (`void Editor::draw() {` matches `void draw() {`)."""
    return QUALIFIED_CALL.sub("", line.strip())


def has_lambda(line: str) -> bool:
    code, _ = strip_code(line)
    return bool(LAMBDA.search(code))


@dataclass
class Scope:
    kind: str
    name: str = ""
    public: bool = True
    header: str = ""


def scopes(lines: List[str]) -> List[List[Scope]]:
    """For each line, the brace scopes open at its start: namespace, type or other (function bodies,
    initialisers, control blocks), with type access and the text that opened each scope."""
    result: List[List[Scope]] = []
    stack: List[Scope] = []
    pending = ""
    in_block = False
    for line in lines:
        result.append(list(stack))
        code, in_block = strip_code(line, in_block)
        if code.lstrip().startswith("#"):
            continue
        access = re.match(r"\s*(public|private|protected)\s*:(?!:)", code)
        if access and stack and stack[-1].kind == "type":
            stack[-1].public = access.group(1) == "public"
            code = code[access.end():]
        for c in code:
            if c == "{":
                if re.search(r"\bnamespace\b|\bextern\s*\"\"", pending):
                    name = re.search(r"\bnamespace\s+([\w:]*)", pending)
                    stack.append(Scope("ns", name.group(1) if name else ""))
                elif re.search(r"\b(class|struct|union|enum)\b", pending) and "(" not in pending and "=" not in pending:
                    keywords = re.findall(r"\b(enum\s+class|enum\s+struct|enum|class|struct|union)\b",
                                          re.sub(r"template\s*<.*?>", "", pending))
                    stack.append(Scope("type", public=not keywords or keywords[-1] != "class"))
                else:
                    stack.append(Scope("other", header=pending.strip()))
                pending = ""
            elif c == "}":
                if stack:
                    stack.pop()
                pending = ""
            elif c == ";":
                pending = ""
            else:
                pending += c
        pending += " "
    return result


TYPE_DECL = re.compile(r"^(?:template\s*<.*>\s*)?(?:class|struct|union|enum(?:\s+class|\s+struct)?)\s+(?:\[\[[^\]]*\]\]\s*)?\w+")
FUNC_DECL = re.compile(r"^(?:template\s*<.*>\s*)?(?:(?:inline|static|constexpr|virtual|explicit|extern|consteval|\[\[\w+\]\])\s+)*"
                       r"(?!(?:return|else|case|goto|delete|new|throw|using|typedef|if|for|while|switch|do|friend)\b)"
                       r"[\w:<>,*&~ ]*?[\w>*&]\s+[*&]*(?:~?\w+|operator\s*\S+)\s*\(")
FIELD_DECL = re.compile(r"^(?:(?:static|constexpr|inline|const|mutable)\s+)*(?!(?:return|using|typedef|friend)\b)"
                        r"[\w:<>,*& ]+?\s+[*&]*\w+(?:\[[^\]]*\])*\s*(?:=[^;]*|\{[^}]*\})?;$")


def documented(lines: List[str], index: int) -> bool:
    j = index - 1
    while j >= 0:
        prev = lines[j].strip()
        if prev.startswith(("template", "[[")) or prev == "":
            if prev == "":
                return False
            j -= 1
            continue
        return prev.startswith(("//", "/*", "*")) or prev.endswith("*/")
    return False


class Checker:
    def __init__(self, repo: Repo, changes: List[Change], max_loss: int, worktree: bool):
        self.repo = repo
        self.changes = changes
        self.max_loss = max_loss
        self.worktree = worktree
        self.findings: List[Finding] = []
        self.notes: List[str] = []

    def add(self, severity: str, check: str, path: str, line: int, message: str) -> None:
        self.findings.append(Finding(severity, check, path, line, message))

    def text_changes(self) -> Iterable[Change]:
        return (c for c in self.changes if not c.binary and c.status != "D")

    def run(self, run_format: bool) -> None:
        # Added lines of the whole change: a removed line found here was moved (a file split), not lost.
        moved_pool = Counter(moved_key(text) for change in self.changes for _, text in change.added if text.strip())
        for change in self.changes:
            self.content_loss(change, moved_pool)
        for change in self.text_changes():
            path = change.path
            if path in SELF:
                continue
            self.hygiene(change)
            if path.startswith(VENDOR):
                continue
            self.line_endings(change)
            self.whitespace(change)
            if path.endswith(CPP_EXT):
                self.cpp(change)
            if path.endswith(".md"):
                self.markdown(change)
        self.registry()
        self.tests_touched()
        if run_format:
            self.clang_format()

    def content_loss(self, change: Change, moved_pool: Counter) -> None:
        lost = moved = 0
        for text in change.removed:
            key = moved_key(text)
            if not key:
                continue
            if moved_pool[key]:
                moved_pool[key] -= 1
                moved += 1
            else:
                lost += 1
        added = len(change.added)
        if change.status == "D" and lost >= self.max_loss:
            self.add("warning", "content-loss", change.path, 0,
                     f"file deleted ({lost} lines not found elsewhere in the change): confirm it is obsolete and "
                     f"nothing still needs it")
        elif lost >= self.max_loss and added * 4 < lost:
            moved_note = f" ({moved} more moved to other files)" if moved else ""
            self.add("warning", "content-loss", change.path, 0,
                     f"{lost} lines removed{moved_note} and only {added} added: a whole-file rewrite or truncated edit? "
                     f"Compare with `git show HEAD:{change.path}` and restore anything dropped by mistake")

    def hygiene(self, change: Change) -> None:
        for number, text in change.added:
            for pattern, label in HYGIENE:
                match = pattern.search(text)
                if not match:
                    continue
                if label in ("Windows user path", "home directory path"):
                    user = match.group(1).strip().strip(".").lower()
                    if not user or user in PLACEHOLDER_USERS or match.group(1).startswith(("[", "<", "$", "%", "{")):
                        continue
                if label == "IPv4 address":
                    octets = [int(g) for g in match.groups()]
                    if max(octets) > 255 or octets[0] in (0, 127, 255) or octets == [1, 1, 1, 1] or octets[:3] == [8, 8, 8]:
                        continue
                    before = text[:match.start()]
                    if re.search(r"(version|v|ver|semver)\s*[:=]?\s*$", before, re.I):
                        continue
                self.add("error", "hygiene", change.path, number,
                         f"{label} in a tracked file: `{match.group(0)[:60]}`. Use a placeholder or a project-relative path")
                break

    def line_endings(self, change: Change) -> None:
        if not self.worktree:
            return
        data = self.repo.raw(change.path)
        if not data or b"\0" in data[:8000]:
            return
        crlf = data.count(b"\r\n")
        lf = data.count(b"\n") - crlf
        if crlf and lf:
            self.add("error", "line-endings", change.path, 0,
                     f"mixed line endings ({crlf} CRLF, {lf} LF). Keep the file's original ending; a rewrite in "
                     f"the other ending turns every line into a change and has hidden lost content before")

    def whitespace(self, change: Change) -> None:
        is_cpp = change.path.endswith(CPP_EXT)
        for number, text in change.added:
            if text != text.rstrip() and not change.path.endswith((".diff", ".patch")):
                self.add("warning", "whitespace", change.path, number, "trailing whitespace (.editorconfig)")
            if is_cpp and text.startswith("\t"):
                self.add("warning", "whitespace", change.path, number, "tab indentation in C++ (.editorconfig: 2 spaces)")
        content = self.repo.text(change.path)
        if content and change.added and not content.endswith("\n"):
            self.add("warning", "whitespace", change.path, 0, "no newline at end of file (.editorconfig)")

    def cpp(self, change: Change) -> None:
        path = change.path
        is_test = "/tests/" in path or path.endswith("_test.cpp")
        content = self.repo.text(path) or ""
        lines = content.split("\n")
        scope_at = scopes(lines) if (path.endswith(HEADER_EXT) or path.startswith(SDK_RUNTIME)) else None
        student = path.startswith(STUDENT)
        for number, text in change.added:
            if trailing_comment(text):
                self.add("error", "trailing-comment", path, number,
                         "comment after code on the same line: move it onto its own line above (AGENTS.md)")
            if student and has_lambda(text):
                self.add("error", "student-lambda", path, number,
                         "lambda in student-facing code: write a named function instead (AGENTS.md)")
            if student and UPDATE_INTERVAL.search(strip_code(text)[0]):
                self.add("warning", "magic-number", path, number,
                         "hard-coded update step: use blit::update_interval_ms / 1000.0f")
            if path.startswith("editor/") and path not in SHARED_CONTROL_FILES and not is_test:
                code = strip_code(text)[0]
                for pattern, message, raw in SHARED_CONTROLS:
                    if pattern.search(text if raw else code):
                        self.add("warning", "shared-control", path, number,
                                 message + ". See docs/runbooks/editor-building-blocks.md")
            if is_test:
                for pattern in TAUTOLOGY:
                    if pattern.search(text):
                        self.add("warning", "test-quality", path, number,
                                 "assertion that cannot fail: assert on behaviour the code under test produces")
            if scope_at is not None and 0 < number <= len(lines):
                stack = scope_at[number - 1]
                if path.startswith(SDK_RUNTIME) and not is_test and not path.startswith("libs/three_d/tests"):
                    bodies = [s for s in stack if s.kind == "other"]
                    if bodies and HOT_FUNCTION.search(bodies[0].header) and ALLOC.search(strip_code(text)[0]):
                        self.add("warning", "hot-path", path, number,
                                 "allocation, file access or parsing inside a per-frame function: do it at load/prepare time")
                if path.endswith(HEADER_EXT) and path.startswith(PUBLIC_HEADERS) and not is_test:
                    self.public_doc(path, lines, number, stack)
        if re.search(r"_tests?\.cpp$", path) and change.status == "A" and not TEST_ASSERT.search(content):
            self.add("warning", "test-quality", path, 0,
                     "new test file with no CHECK/EXPECT/ASSERT: a test must fail when the behaviour breaks")

    def public_doc(self, path: str, lines: List[str], number: int, stack: List[Scope]) -> None:
        if any(s.kind == "other" for s in stack):
            return
        if any(s.kind == "ns" and s.name in ("", "detail") or s.name.endswith("::detail") for s in stack):
            return
        if any(s.kind == "type" and not s.public for s in stack):
            return
        code = strip_code(lines[number - 1])[0].strip()
        in_type = bool(stack) and stack[-1].kind == "type"
        is_decl = (TYPE_DECL.match(code) and not code.endswith(";")) or FUNC_DECL.match(code) or \
                  (in_type and FIELD_DECL.match(code))
        if is_decl and not documented(lines, number - 1):
            self.add("warning", "api-docs", path, number, "public declaration without a /// @brief comment above it")

    def markdown(self, change: Change) -> None:
        if not change.path.startswith(DOCS) and change.path != "editor/README.md" and not change.path.startswith(STUDENT):
            return
        content = self.repo.text(change.path) or ""
        in_cpp, fence = set(), None
        for number, text in enumerate(content.split("\n"), 1):
            match = re.match(r"\s*(```|~~~)\s*([\w+#-]*)", text)
            if match:
                if fence is None:
                    fence = match.group(2).lower() or "plain"
                else:
                    fence = None
                continue
            if fence in ("cpp", "c++", "cxx", "c", "hpp", "h"):
                in_cpp.add(number)
        for number, text in change.added:
            if number in in_cpp:
                if has_lambda(text):
                    self.add("error", "student-lambda", change.path, number,
                             "lambda in a documentation snippet: show a named function instead")
                if trailing_comment(text):
                    self.add("warning", "trailing-comment", change.path, number,
                             "comment after code in a documentation snippet: put it on its own line above")

    def registry(self) -> None:
        touched = [c for c in self.changes if c.path.endswith(CPP_EXT) and c.path not in SELF and
                   (any("SDK_COMPONENT" in t for _, t in c.added) or any("SDK_COMPONENT" in t for t in c.removed))]
        json_changed = [c for c in self.changes if c.path.endswith("registry.json")]
        if not touched and not json_changed:
            return
        sources: Dict[str, List[str]] = {}
        for path in self.repo.git("grep", "-l", "SDK_COMPONENT", "--", "*.cpp", check=False).splitlines():
            if "/tests/" in path or path.startswith(("docs/", "editor/")) or path.startswith(VENDOR):
                continue
            text = self.repo.context(path)
            if not text or "SDK_COMPONENT" not in text:
                continue
            code = "\n".join(strip_code(line)[0] for line in text.split("\n"))
            for match in COMPONENT.finditer(code):
                sources[match.group(1)] = re.findall(r"\w+", match.group(2))
        if touched and not json_changed:
            self.add("warning", "registry", touched[0].path, 0,
                     "SDK_COMPONENT changed but no registry.json changed: rebuild the registry exporter and copy the "
                     "regenerated registry.json into each project that uses the component (skill add-component-field)")
        targets = {}
        for cmake in self.repo.git("grep", "-l", "blit_component_metadata", "--", "*CMakeLists.txt", check=False).splitlines():
            for match in METADATA.finditer(self.repo.context(cmake) or ""):
                targets[posixpath.dirname(cmake)] = match.group(1)
        for path in self.repo.git("ls-files", "*registry.json").splitlines():
            if "/fixtures/" in path:
                continue
            try:
                components = json.loads(self.repo.context(path) or "{}").get("components", {})
            except ValueError as error:
                self.add("error", "registry", path, 0, f"invalid JSON: {error}")
                continue
            stale = False
            for name, fields in components.items():
                if name not in sources or not isinstance(fields, dict):
                    continue
                extra = [f for f in fields if f not in sources[name]]
                missing = [f for f in sources[name] if f not in fields]
                if extra:
                    self.add("warning", "registry", path, 0,
                             f"{name} lists fields the source no longer has: {', '.join(extra)}")
                if missing:
                    self.add("warning", "registry", path, 0,
                             f"{name} lacks fields from SDK_COMPONENT: {', '.join(missing)} (the editor back-fills SDK "
                             f"built-ins when it loads, never a game's own components)")
                stale = stale or bool(extra or missing)
            folder = posixpath.dirname(path)
            if stale and folder in targets:
                self.notes.append(f"regenerate {path}: build target `{targets[folder]}` in that project's build, then "
                                  f"copy the registry.json it writes over the tracked file")

    def tests_touched(self) -> None:
        code = [c for c in self.text_changes() if c.path.endswith(CPP_EXT) and c.path.startswith(SOURCE_ROOTS)
                and "/tests/" not in c.path and not c.path.endswith("_test.cpp") and c.added]
        tests = [c for c in self.changes if "/tests/" in c.path or c.path.endswith("_test.cpp")]
        if code and not tests:
            self.add("warning", "tests", code[0].path, 0,
                     f"{len(code)} source file(s) changed and no test changed: a behaviour change needs a focused "
                     f"test (skill add-focused-test); ignore for pure refactors")

    def clang_format(self) -> None:
        config = next((n for n in (".clang-format", "_clang-format") if (self.repo.root / n).exists()), None)
        targets = [c for c in self.text_changes() if c.path.endswith(CPP_EXT) and c.added and not c.path.startswith(VENDOR)]
        if not targets:
            return
        if not config:
            self.notes.append("clang-format: skipped, the repo has no .clang-format; match the surrounding code's style by hand")
            return
        exe = os.environ.get("CLANG_FORMAT") or shutil.which("clang-format")
        if not exe or not self.worktree:
            self.notes.append("clang-format: skipped (" + ("not found; set CLANG_FORMAT" if not exe else "commit mode") + ")")
            return
        for change in targets:
            ranges, start, last = [], None, None
            for number, _ in change.added:
                if start is None or number != last + 1:
                    if start is not None:
                        ranges.append((start, last))
                    start = number
                last = number
            ranges.append((start, last))
            args = [exe, "--dry-run", "--style=file"] + [f"--lines={a}:{b}" for a, b in ranges] + [change.path]
            result = subprocess.run(args, cwd=self.repo.root, capture_output=True, text=True)
            for line in result.stderr.splitlines():
                match = re.match(r".*?:(\d+):\d+: (?:warning|error): (.*)", line)
                if match:
                    self.add("error", "format", change.path, int(match.group(1)), match.group(2))


def cmake_commands(text: str) -> Iterable[Tuple[str, List[str]]]:
    text = re.sub(r"(?m)#.*$", "", text)
    for match in re.finditer(r"\b(add_executable|add_test|gtest_discover_tests|editor_test|set)\s*\(", text):
        depth, i = 1, match.end()
        while i < len(text) and depth:
            depth += {"(": 1, ")": -1}.get(text[i], 0)
            i += 1
        body = text[match.end():i - 1]
        yield match.group(1), re.findall(r'"[^"]*"|[^\s"]+', body)


@dataclass
class Target:
    name: str
    folder: str
    sources: List[str] = field(default_factory=list)
    tests: List[str] = field(default_factory=list)
    gtest: bool = False


def test_targets(repo: Repo) -> Dict[str, Target]:
    targets: Dict[str, Target] = {}
    files = [p for p in repo.git("ls-files", "*CMakeLists.txt", "*.cmake").splitlines()
             if any(p.startswith(prefix) for prefix in TEST_BUILDS) and not p.startswith(VENDOR)]
    for cmake in files:
        folder = posixpath.dirname(cmake)
        variables = {"CMAKE_CURRENT_SOURCE_DIR": folder, "CMAKE_CURRENT_LIST_DIR": folder}

        def expand(token: str) -> List[str]:
            token = token.strip('"')
            token = re.sub(r"\$\{(\w+)\}", lambda m: variables.get(m.group(1), "\0"), token)
            if "\0" in token or "$<" in token:
                return []
            return token.split(";")

        for command, args in cmake_commands(repo.context(cmake) or ""):
            if command == "set" and args:
                variables[args[0]] = ";".join(sum((expand(a) for a in args[1:] if a not in ("CACHE", "PARENT_SCOPE")), []))
            elif command == "add_executable" and args:
                name = args[0]
                sources = [posixpath.normpath(posixpath.join(folder, s)) if not posixpath.isabs(s) else s
                           for a in args[1:] for s in expand(a) if s not in ("EXCLUDE_FROM_ALL", "WIN32")]
                targets.setdefault(name, Target(name, folder)).sources = sources
            elif command == "editor_test" and args:
                name = "editor_test_" + args[0]
                sources, mode = [], None
                for a in args[1:]:
                    if a in ("SOURCES", "LIBS"):
                        mode = a
                    elif mode == "SOURCES":
                        sources += [posixpath.normpath(posixpath.join(folder, s)) for s in expand(a)]
                target = targets.setdefault(name, Target(name, folder))
                target.sources, target.tests = sources, ["Editor." + args[0]]
            elif command == "add_test" and "NAME" in args and "COMMAND" in args:
                test = args[args.index("NAME") + 1]
                exe = args[args.index("COMMAND") + 1]
                targets.setdefault(exe, Target(exe, folder)).tests.append(test)
            elif command == "gtest_discover_tests" and args:
                targets.setdefault(args[0], Target(args[0], folder)).gtest = True
    return targets


def include_graph(repo: Repo) -> Dict[str, Set[str]]:
    files = [p for p in repo.git("ls-files", *[r + "*" for r in SOURCE_ROOTS]).splitlines()
             if p.endswith(CPP_EXT) and not p.startswith(VENDOR)]
    by_name: Dict[str, List[str]] = defaultdict(list)
    for path in files:
        by_name[posixpath.basename(path)].append(path)
    known = set(files)
    graph: Dict[str, Set[str]] = {}
    for path in files:
        text = repo.context(path) or ""
        edges = set()
        for name in re.findall(r'(?m)^\s*#\s*include\s*"([^"]+)"', text):
            local = posixpath.normpath(posixpath.join(posixpath.dirname(path), name))
            if local in known:
                edges.add(local)
            else:
                edges.update(by_name.get(posixpath.basename(name), []))
        graph[path] = edges
    return graph


def test_plan(repo: Repo, changes: List[Change]) -> List[str]:
    changed = {c.path for c in changes if c.path.endswith(CPP_EXT) or c.path.endswith(("CMakeLists.txt", ".cmake"))}
    changed = {p for p in changed if p.startswith(SOURCE_ROOTS)}
    if not changed:
        return []
    for path in list(changed):
        stem, ext = posixpath.splitext(path)
        if ext in (".cpp", ".cc", ".cxx"):
            changed.update(stem + h for h in HEADER_EXT)
    targets = test_targets(repo)
    graph = include_graph(repo)
    plans: Dict[str, Tuple[Set[str], Set[str]]] = defaultdict(lambda: (set(), set()))
    for target in targets.values():
        seen, todo = set(), list(target.sources)
        while todo:
            node = todo.pop()
            if node not in seen:
                seen.add(node)
                todo.extend(graph.get(node, ()))
        if not seen & changed:
            continue
        prefix = next((p for p in TEST_BUILDS if (target.folder + "/").startswith(p)), None)
        if prefix is None or not (target.tests or target.gtest):
            continue
        names, regex = plans[prefix]
        names.add(target.name)
        if target.gtest:
            for source in target.sources:
                if "/tests/" in source or source.endswith("_test.cpp"):
                    regex.update(rf"{s}\." for s in re.findall(r"\bTEST(?:_F|_P)?\s*\(\s*(\w+)", repo.context(source) or ""))
        regex.update("^" + re.escape(t) + "$" for t in target.tests)
    lines = []
    for prefix, (names, regex) in sorted(plans.items()):
        build, configure = TEST_BUILDS[prefix]
        pattern = "|".join(sorted({r if r.startswith("^") else "^" + r for r in regex}))
        lines.append(f"# {prefix} (configure once: {configure})")
        lines.append(f"cmake --build {build} --config Release --target {' '.join(sorted(names))}")
        lines.append(f'ctest --test-dir {build} -C Release -R "{pattern}" --output-on-failure')
    return lines


def main(argv: Optional[List[str]] = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("paths", nargs="*", help="limit the check to these files or folders")
    parser.add_argument("--base", help="compare the working tree with this revision instead of HEAD")
    parser.add_argument("--commit", help="check the change made by this commit")
    parser.add_argument("--all-lines", action="store_true", help="treat every line of the given paths as changed")
    parser.add_argument("--max-loss", type=int, default=40, help="lines a file may lose before the content-loss warning (default 40)")
    parser.add_argument("--strict", action="store_true", help="fail on warnings too")
    parser.add_argument("--no-format", action="store_true", help="skip clang-format")
    parser.add_argument("--no-tests", action="store_true", help="do not print the scoped test commands")
    parser.add_argument("--repo", help=argparse.SUPPRESS)
    args = parser.parse_args(argv)
    if args.all_lines and not args.paths:
        parser.error("--all-lines needs paths")
    if args.commit and args.base:
        parser.error("use either --commit or --base")
    started = time.monotonic()
    start_dir = Path(args.repo) if args.repo else Path(__file__).resolve().parent
    top = subprocess.run(["git", "rev-parse", "--show-toplevel"], cwd=start_dir, capture_output=True, text=True)
    if top.returncode != 0:
        print("agent_check: not inside a git repository", file=sys.stderr)
        return 2
    root = Path(top.stdout.strip())
    repo = Repo(root, args.commit)
    paths = []
    for p in args.paths:
        absolute = Path(p) if Path(p).is_absolute() else Path.cwd() / p
        try:
            paths.append(absolute.resolve().relative_to(root.resolve()).as_posix() if absolute.exists() else Path(p).as_posix())
        except ValueError:
            paths.append(Path(p).as_posix())
    changes = collect(repo, paths, args.base, args.all_lines)
    scope = f"commit {args.commit}" if args.commit else (f"since {args.base}" if args.base else "working tree vs HEAD")
    if args.all_lines:
        scope = "all lines of the given paths"
    if not changes:
        print(f"agent_check: no changes ({scope}). Nothing to check.")
        return 0
    checker = Checker(repo, changes, args.max_loss, worktree=not args.commit)
    checker.run(run_format=not args.no_format)
    errors = [f for f in checker.findings if f.severity == "error"]
    warnings = [f for f in checker.findings if f.severity == "warning"]
    print(f"agent_check: {len(changes)} changed file(s), {scope}")
    for title, group in (("ERRORS", errors), ("WARNINGS", warnings)):
        if group:
            print(f"\n{title} ({len(group)})")
            for finding in group:
                print("  " + str(finding))
    for note in dict.fromkeys(checker.notes):
        print("note: " + note)
    if not args.no_tests:
        plan = test_plan(repo, changes)
        if plan:
            print("\nRun only these tests (build dirs from docs/runbooks):")
            print("\n".join("  " + line for line in plan))
        elif any(c.path.endswith(CPP_EXT) and c.path.startswith(SOURCE_ROOTS) for c in changes):
            print("\nNo registered test covers the changed C++ files: add one (skill add-focused-test).")
    failed = bool(errors) or (args.strict and bool(warnings))
    print(f"\nagent_check: {len(errors)} error(s), {len(warnings)} warning(s) in {time.monotonic() - started:.1f}s"
          + (" - FAILED" if failed else " - ok"))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
