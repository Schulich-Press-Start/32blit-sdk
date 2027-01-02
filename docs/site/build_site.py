"""Build the developer documentation site: python docs/site/build_site.py

Authoring only: python -m pip install markdown-it-py==4.2.0 Pygments==2.21.0
API pages need Doxygen 1.13.2: on PATH, or set the DOXYGEN environment variable
to doxygen.exe. Without Doxygen the last XML in docs/site/build/xml is reused.

Options:
  --check-snippets   also write every C++ example to docs/site/build/snippets/
                     (one translation unit per page group) for compile checks.

Readers need only docs/site/html/ (open index.html from the filesystem).
"""
from __future__ import annotations

from dataclasses import dataclass, field
from html import escape
from pathlib import Path
import copy
import json
import os
import posixpath
import re
import shutil
import subprocess
import sys
import xml.etree.ElementTree as ET

from markdown_it import MarkdownIt
from pygments import highlight
from pygments.formatters import HtmlFormatter
from pygments.lexers import get_lexer_by_name
from pygments.util import ClassNotFound

SITE = Path(__file__).resolve().parent
REPO = SITE.parent.parent
SRC = SITE / "src"
OUT = SITE / "html"
BUILD = SITE / "build"
XML_DIR = BUILD / "xml"
THEME = SITE / "theme"

SITE_TITLE = "32blit SDK"
SECTIONS = (
    ("start", "Getting started"),
    ("api", "API reference"),
    ("editor", "Editor manual"),
)

# API modules. Each header belongs to the first module whose prefix matches.
# Pages: src/api/<slug>.md (overview, required) and optional
# src/api/<slug>/<Page>.md supplements for generated class or header pages.
@dataclass
class Module:
    slug: str
    title: str
    prefixes: tuple
    order: int
    classes: list = field(default_factory=list)
    headers: dict = field(default_factory=dict)  # header path -> HeaderPage


MODULES = [
    Module("engine", "Engine", ("32blit/engine/", "32blit/32blit.hpp", "32blit/contrib.hpp"), 10),
    Module("particles", "Particles", ("32blit/engine/particle.hpp",), 20),
    Module("graphics", "Graphics", ("32blit/graphics/",), 30),
    Module("audio", "Audio", ("32blit/audio/",), 40),
    Module("types", "Math and types", ("32blit/types/", "32blit/math/"), 50),
    Module("world", "World and scenes", ("libs/world/",), 60),
    Module("game_scene", "Game scene", ("libs/game_scene/",), 70),
    Module("three_d", "3D renderer", ("libs/three_d/",), 80),
    Module("bridge", "Debug bridge", ("libs/bridge/",), 90),
]
# More specific prefixes must win, so match the longest prefix.

DASHES = re.compile("[\u2013\u2014]")
warnings: list[str] = []


def warn(message: str) -> None:
    warnings.append(message)


def rel_url(from_page: str, target: str) -> str:
    """Relative URL from one output page (root-relative path) to another."""
    path, _, anchor = target.partition("#")
    if not path:
        return "#" + anchor
    result = posixpath.relpath(path, posixpath.dirname(from_page) or ".")
    return result + ("#" + anchor if anchor else "")


def slugify(text: str) -> str:
    text = re.sub(r"<[^>]+>", "", text).lower()
    text = re.sub(r"[^a-z0-9_ -]", "", text)
    return re.sub(r"[ ]+", "-", text.strip()) or "section"


# ---------------------------------------------------------------- highlighting

FORMATTER = HtmlFormatter(nowrap=True)
LANG_ALIASES = {"c++": "cpp", "sh": "bash", "shell": "bash", "ps": "powershell", "": "text"}


def highlight_code(code: str, lang: str) -> str:
    lang = LANG_ALIASES.get(lang, lang)
    try:
        lexer = get_lexer_by_name(lang)
    except ClassNotFound:
        warn(f"unknown code language '{lang}'")
        lexer = get_lexer_by_name("text")
    body = highlight(code, lexer, FORMATTER)
    return f'<pre class="hl"><code class="language-{escape(lang)}">{body}</code></pre>\n'


# ---------------------------------------------------------------- pages

@dataclass
class Page:
    out: str  # root-relative output path, e.g. "api/engine.html"
    title: str
    section: str  # "", "start", "api", "editor"
    order: int = 1000
    group: str = ""
    summary: str = ""
    nav_title: str = ""
    body: str = ""  # rendered HTML
    toc: list = field(default_factory=list)  # (level, id, text)
    source: Path | None = None
    markdown: str = ""
    module: str = ""  # API module slug for generated pages
    kind: str = "page"  # page, module, class, header
    search: list = field(default_factory=list)  # extra search entries
    folder: str = ""  # subfolder inside the section, e.g. "tutorials"


def read_front_matter(path: Path) -> tuple[dict, str]:
    text = path.read_text(encoding="utf-8")
    if "\r" in text:
        warn(f"{path.relative_to(REPO)}: CRLF line endings (use LF)")
        text = text.replace("\r\n", "\n")
    meta: dict = {}
    if text.startswith("---\n"):
        end = text.find("\n---\n", 4)
        if end < 0:
            raise SystemExit(f"{path}: unterminated front matter")
        for number, line in enumerate(text[4:end].splitlines(), 2):
            if not line.strip() or line.lstrip().startswith("#"):
                continue
            key, sep, value = line.partition(":")
            if not sep:
                raise SystemExit(f"{path}:{number}: expected 'key: value'")
            meta[key.strip()] = value.strip()
        # Blank lines keep Markdown line numbers equal to file line numbers.
        text = "\n" * text[:end + 5].count("\n") + text[end + 5:]
    if "title" not in meta:
        raise SystemExit(f"{path}: front matter needs a title")
    return meta, text


def page_from_markdown(path: Path, section: str) -> Page:
    meta, text = read_front_matter(path)
    rel = path.relative_to(SRC).with_suffix(".html").as_posix()
    try:
        order = int(meta.get("order", 1000))
    except ValueError:
        raise SystemExit(f"{path}: order must be an integer")
    # Pages in a section subfolder (src/editor/tutorials/) form one nav group named after the folder.
    folder = path.parent.relative_to(SRC / section).as_posix() if section else "."
    folder = "" if folder == "." else folder
    group = folder.replace("/", " ").replace("-", " ").capitalize() if folder else meta.get("group", "")
    return Page(out=rel, title=meta["title"], section=section, order=order,
                group=group, summary=meta.get("summary", ""),
                nav_title=meta.get("nav_title", ""), source=path, markdown=text, folder=folder)


def nav_key(page: Page) -> tuple:
    """Section order: top-level pages first, then each subfolder, by order and title inside each."""
    return (page.folder, page.order, page.title.lower())


# ---------------------------------------------------------------- markdown

class Renderer:
    def __init__(self, symbols: dict, page_paths: set):
        self.symbols = symbols
        self.page_paths = page_paths
        md = MarkdownIt("commonmark", {"html": True}).enable("table")
        md.add_render_rule("fence", self._fence)
        md.core.ruler.push("site_headings", self._headings)
        self.md = md
        self.page: Page | None = None

    def _fence(self, tokens, index, options, env):
        token = tokens[index]
        lang = token.info.split()[0] if token.info.strip() else ""
        if not token.content.strip():
            warn(f"{self.page.source.relative_to(REPO)}:{token.map[0] + 1}: empty code block")
        return highlight_code(token.content, lang)

    def _headings(self, state):
        used: set = set()
        tokens = state.tokens
        for index, token in enumerate(tokens):
            if token.type == "heading_open":
                inline = tokens[index + 1]
                text = "".join(child.content for child in (inline.children or [])
                               if child.type in ("text", "code_inline"))
                anchor = slugify(text)
                base, count = anchor, 2
                while anchor in used:
                    anchor = f"{base}-{count}"
                    count += 1
                used.add(anchor)
                token.attrSet("id", anchor)
                level = int(token.tag[1])
                if token.tag == "h1":
                    warn(f"{self.page.source.relative_to(REPO)}: use ## headings; the title is the h1")
                if level in (2, 3):
                    self.page.toc.append((level, anchor, text))
            elif token.type == "inline":
                for child in token.children or []:
                    if child.type == "link_open":
                        self._fix_link(child)
                    elif child.type == "image":
                        self._check_image(child)

    def _fix_link(self, token):
        href = token.attrGet("href") or ""
        if re.match(r"^[a-z]+:", href) or href.startswith("#"):
            return
        path, _, anchor = href.partition("#")
        if path.endswith(".md"):
            path = path[:-3] + ".html"
        target = posixpath.normpath(posixpath.join(posixpath.dirname(self.page.out), path))
        if path.endswith(".html") and target not in self.page_paths:
            warn(f"{self.page.source.relative_to(REPO)}: broken link {href}")
        token.attrSet("href", path + ("#" + anchor if anchor else ""))

    def _check_image(self, token):
        src = token.attrGet("src") or ""
        if re.match(r"^[a-z]+:", src):
            warn(f"{self.page.source.relative_to(REPO)}: remote image {src}")
            return
        local = (self.page.source.parent / src).resolve()
        if not local.is_file():
            warn(f"{self.page.source.relative_to(REPO)}: missing image {src}")
        if not token.content.strip():
            warn(f"{self.page.source.relative_to(REPO)}: image {src} has no alt text")

    def symbol_links(self, text: str) -> str:
        """Replace [[Symbol]] and [[Symbol|text]] outside fenced code."""
        parts = re.split(r"(^```.*?^```)", text, flags=re.S | re.M)
        for index in range(0, len(parts), 2):
            parts[index] = re.sub(r"\[\[([^\]|]+)(?:\|([^\]]+))?\]\]", self._symbol, parts[index])
        return "".join(parts)

    def _symbol(self, match):
        name = match.group(1).strip()
        label = match.group(2) or name
        target = resolve_symbol(self.symbols, name)
        if target is None:
            warn(f"{self.page.source.relative_to(REPO)}: unknown API symbol [[{name}]]")
            return f"`{label}`"
        url = rel_url(self.page.out, target)
        if match.group(2):
            return f"[{label}]({url})"
        return f"[`{label}`]({url})"

    def render(self, page: Page, text: str) -> str:
        self.page = page
        if DASHES.search(text):
            for number, line in enumerate(text.splitlines(), 1):
                if DASHES.search(line):
                    warn(f"{page.source.relative_to(REPO)}:{number}: en or em dash in prose")
        html = self.md.render(self.symbol_links(text))
        html = re.sub(r"<blockquote>\n<p>(Note|Tip|Warning):",
                      lambda m: f'<blockquote class="callout {m.group(1).lower()}">\n<p><strong>{m.group(1)}:</strong>',
                      html)
        html = re.sub(r'<p><img src="([^"]+)" alt="([^"]*)" ?/?></p>',
                      r'<figure><img src="\1" alt="\2" loading="lazy"><figcaption>\2</figcaption></figure>', html)
        html = html.replace("<table>", '<div class="table-wrap"><table>').replace("</table>", "</table></div>")
        return html


def resolve_symbol(symbols: dict, name: str):
    name = name.replace("()", "")
    if name in symbols:
        return symbols[name]
    for prefix in ("blit::", "sdk::"):
        if prefix + name in symbols:
            return symbols[prefix + name]
    tails = [key for key in symbols if key.endswith("::" + name)]
    if len(tails) >= 1:
        return symbols[sorted(tails, key=len)[0]]
    return None


# ---------------------------------------------------------------- doxygen

def run_doxygen() -> None:
    exe = os.environ.get("DOXYGEN") or shutil.which("doxygen")
    if not exe:
        for candidate in (Path.home() / "tools/doxygen/doxygen.exe",
                          Path("C:/Program Files/doxygen/bin/doxygen.exe")):
            if candidate.is_file():
                exe = str(candidate)
                break
    if not exe:
        if (XML_DIR / "index.xml").is_file():
            print("doxygen not found: reusing docs/site/build/xml")
            return
        warn("doxygen not found and no XML in docs/site/build/xml: API pages show overviews only")
        return
    if XML_DIR.exists():
        shutil.rmtree(XML_DIR)
    BUILD.mkdir(parents=True, exist_ok=True)
    subprocess.run([exe, str(SITE / "Doxyfile")], cwd=REPO, check=True)
    log = BUILD / "doxygen-warnings.log"
    if log.is_file():
        for line in log.read_text(encoding="utf-8", errors="replace").splitlines():
            if line.strip():
                warn("doxygen: " + line.strip().replace(str(REPO).replace("\\", "/") + "/", ""))


@dataclass
class Member:
    id: str
    kind: str
    name: str
    elem: ET.Element
    owner: str  # qualified owner name
    header: str
    anchor: str = ""
    page: str = ""

    @property
    def documented(self) -> bool:
        return has_text(self.elem.find("briefdescription")) or has_text(self.elem.find("detaileddescription"))


@dataclass
class ClassInfo:
    id: str
    name: str  # qualified
    kind: str
    elem: ET.Element
    header: str
    module: Module
    page: str = ""
    members: list = field(default_factory=list)


@dataclass
class HeaderPage:
    path: str
    module: Module
    page: str = ""
    brief: ET.Element | None = None
    detail: ET.Element | None = None
    members: list = field(default_factory=list)
    classes: list = field(default_factory=list)


def has_text(elem) -> bool:
    """True for a description with real text; a "TODO: Document" placeholder does not count."""
    if elem is None:
        return False
    text = "".join(elem.itertext()).strip()
    return bool(text) and not text.upper().startswith("TODO")


def module_for(header: str):
    """The module documenting a header; None for sources and unlisted paths."""
    if not header.endswith(".hpp"):
        return None
    best, length = None, -1
    for module in MODULES:
        for prefix in module.prefixes:
            if header.startswith(prefix) and len(prefix) > length:
                best, length = module, len(prefix)
    return best


def header_of(elem) -> str:
    location = elem.find("location")
    if location is None:
        return ""
    return location.get("declfile") or location.get("file") or ""


SKIP_NAMESPACE = re.compile(r"(^|::)(detail|internal|impl|\w+_detail|@\d+|anonymous_namespace\{.*\})(::|$)")


def inherit_group_doc(section) -> None:
    """Give undocumented members of a `@name ... @{ @}` group the group's description."""
    description = section.find("description")
    if section.get("kind") != "user-defined" or not has_text(description):
        return
    for member in section.findall("memberdef"):
        brief = member.find("briefdescription")
        if has_text(brief) or has_text(member.find("detaileddescription")):
            continue
        if brief is None:
            brief = ET.SubElement(member, "briefdescription")
        brief.clear()
        brief.extend(copy.deepcopy(child) for child in description)


class ApiModel:
    def __init__(self):
        self.classes: dict[str, ClassInfo] = {}
        self.members: dict[str, Member] = {}
        self.urls: dict[str, str] = {}  # refid -> root-relative URL
        self.symbols: dict[str, str] = {}  # qualified name -> URL
        self.loaded = False

    def load(self) -> None:
        index = XML_DIR / "index.xml"
        if not index.is_file():
            return
        self.loaded = True
        root = ET.parse(index).getroot()
        compounds = [(c.get("refid"), c.get("kind")) for c in root.findall("compound")]
        for refid, kind in compounds:
            if kind not in ("class", "struct", "union", "namespace", "file"):
                continue
            definition = ET.parse(XML_DIR / f"{refid}.xml").getroot().find("compounddef")
            if kind in ("class", "struct", "union"):
                self._load_class(definition)
            elif kind == "namespace":
                self._load_namespace(definition)
            else:
                self._load_file(definition)
        self._assign_pages()

    def _load_class(self, definition) -> None:
        name = definition.findtext("compoundname")
        if SKIP_NAMESPACE.search(name) or definition.get("prot") not in (None, "public"):
            return
        header = header_of(definition)
        module = module_for(header)
        if module is None:
            return
        info = ClassInfo(definition.get("id"), name, definition.get("kind"), definition, header, module)
        for section in definition.findall("sectiondef"):
            inherit_group_doc(section)
            for member in section.findall("memberdef"):
                overridable = (member.get("prot") == "protected" and member.get("kind") == "function"
                               and member.get("virt") in ("virtual", "pure-virtual"))
                if (member.get("prot") != "public" and not overridable) or member.get("kind") in ("friend",):
                    continue
                if member.findtext("name", "").startswith("@") or is_deleted(member):
                    continue
                info.members.append(Member(member.get("id"), member.get("kind"), member.findtext("name"),
                                           member, name, header))
        self.classes[info.id] = info
        module.classes.append(info)
        module.headers.setdefault(header, HeaderPage(header, module)).classes.append(info)

    def _load_namespace(self, definition) -> None:
        name = definition.findtext("compoundname")
        if SKIP_NAMESPACE.search(name):
            return
        for section in definition.findall("sectiondef"):
            inherit_group_doc(section)
            for member in section.findall("memberdef"):
                self._add_free(member, name)

    def _load_file(self, definition) -> None:
        path = definition.findtext("location/[@file]") or header_of(definition)
        module = module_for(path)
        if module is None:
            return
        page = module.headers.setdefault(path, HeaderPage(path, module))
        page.brief = definition.find("briefdescription")
        page.detail = definition.find("detaileddescription")
        for section in definition.findall("sectiondef"):
            inherit_group_doc(section)
            for member in section.findall("memberdef"):
                if member.get("kind") != "define":
                    self._add_free(member, "")

    def _add_free(self, member, owner: str) -> None:
        if member.get("kind") in ("friend", "define") or member.findtext("name", "").startswith("@"):
            return
        if member.get("id") in self.members:
            return
        header = header_of(member)
        module = module_for(header)
        if module is None:
            return
        info = Member(member.get("id"), member.get("kind"), member.findtext("name"), member, owner, header)
        self.members[info.id] = info
        module.headers.setdefault(header, HeaderPage(header, module)).members.append(info)

    def _assign_pages(self) -> None:
        for module in MODULES:
            used: set = set()
            for info in sorted(module.classes, key=lambda c: c.name):
                short = re.sub(r"^(blit|sdk)::", "", info.name)
                stem = re.sub(r"[^A-Za-z0-9_]+", ".", short).strip(".")
                base, count = stem, 2
                while stem.lower() in used:
                    stem = f"{base}-{count}"
                    count += 1
                used.add(stem.lower())
                info.page = f"api/{module.slug}/{stem}.html"
                self.urls[info.id] = info.page
                self.symbols[info.name] = info.page
                self._anchor_members(info.members, info.page, info.name)
            for path, header in module.headers.items():
                stem = "header." + Path(path).stem
                header.page = f"api/{module.slug}/{stem}.html"
                self._anchor_members(header.members, header.page, None)

    def _anchor_members(self, members, page, owner) -> None:
        used: dict = {}
        for member in members:
            base = slugify(member.name.replace("~", "dtor-").replace("operator", "operator-")) or "member"
            count = used.get(base, 0) + 1
            used[base] = count
            member.anchor = base if count == 1 else f"{base}-{count}"
            member.page = page
            url = f"{page}#{member.anchor}"
            self.urls[member.id] = url
            qualified = f"{owner}::{member.name}" if owner else (
                f"{member.owner}::{member.name}" if member.owner else member.name)
            self.symbols.setdefault(qualified, url)
            if member.kind == "enum":
                for value in member.elem.findall("enumvalue"):
                    self.urls[value.get("id")] = url
                    self.symbols.setdefault(f"{qualified}::{value.findtext('name')}", url)


# ---------------------------------------------------------------- doxygen XML -> HTML

class DoxHtml:
    """Convert Doxygen description XML into HTML for one output page."""

    def __init__(self, model: ApiModel, page: str):
        self.model = model
        self.page = page

    def link(self, refid: str, text: str) -> str:
        target = self.model.urls.get(refid)
        if target is None:
            return text
        return f'<a href="{escape(rel_url(self.page, target))}">{text}</a>'

    def linked(self, elem) -> str:
        """Linked text such as <type> or <defval>."""
        if elem is None:
            return ""
        parts = [escape(elem.text or "")]
        for child in elem:
            if child.tag == "ref":
                parts.append(self.link(child.get("refid"), escape("".join(child.itertext()))))
            else:
                parts.append(escape("".join(child.itertext())))
            parts.append(escape(child.tail or ""))
        return re.sub(r" ((?:\*|&amp;)+)", r"\1", "".join(parts).strip())

    def code_text(self, elem) -> str:
        return "\n".join(self._codeline(line) for line in elem.findall("codeline")) + "\n"

    def _codeline(self, elem) -> str:
        out = []

        def walk(node):
            if node.tag == "sp":
                out.append(" ")
            elif node.text:
                out.append(node.text)
            for child in node:
                walk(child)
                if child.tail:
                    out.append(child.tail)
        walk(elem)
        return "".join(out)

    def inline(self, elem) -> str:
        parts = [escape(elem.text or "")]
        for child in elem:
            parts.append(self.node(child))
            parts.append(escape(child.tail or ""))
        return "".join(parts)

    def node(self, elem) -> str:
        tag = elem.tag
        if tag == "para":
            return self.para(elem)
        if tag == "computeroutput":
            return f"<code>{self.inline(elem)}</code>"
        if tag == "ref":
            return self.link(elem.get("refid"), self.inline(elem))
        if tag in ("bold",):
            return f"<strong>{self.inline(elem)}</strong>"
        if tag in ("emphasis",):
            return f"<em>{self.inline(elem)}</em>"
        if tag == "ulink":
            return f'<a href="{escape(elem.get("url", ""))}">{self.inline(elem)}</a>'
        if tag in ("itemizedlist", "orderedlist"):
            list_tag = "ul" if tag == "itemizedlist" else "ol"
            items = "".join(f"<li>{self.blocks(item)}</li>" for item in elem.findall("listitem"))
            return f"<{list_tag}>{items}</{list_tag}>"
        if tag == "programlisting":
            return highlight_code(self.code_text(elem), "cpp")
        if tag == "verbatim":
            return f"<pre>{escape(elem.text or '')}</pre>"
        if tag == "linebreak":
            return "<br>"
        if tag in ("ndash", "mdash"):
            warn(f"{self.page}: en or em dash in a header comment (write commas or parentheses)")
            return "-"
        if tag in ("simplesect", "parameterlist", "xrefsect", "anchor", "indexentry"):
            return ""  # handled by the member renderer or not shown
        if tag == "heading":
            return f"<h4>{self.inline(elem)}</h4>"
        if tag == "table":
            rows = []
            for row in elem.findall("row"):
                cells = "".join(
                    f"<{'th' if entry.get('thead') == 'yes' else 'td'}>{self.blocks(entry)}</{'th' if entry.get('thead') == 'yes' else 'td'}>"
                    for entry in row.findall("entry"))
                rows.append(f"<tr>{cells}</tr>")
            return f'<div class="table-wrap"><table>{"".join(rows)}</table></div>'
        if tag in ("sp",):
            return " "
        return self.inline(elem)

    def para(self, elem) -> str:
        # Block children (lists, code) cannot live inside <p>: split around them.
        out, current = [], [escape(elem.text or "")]
        for child in elem:
            if child.tag in ("itemizedlist", "orderedlist", "programlisting", "verbatim", "table", "heading"):
                out.append(("p", "".join(current)))
                out.append(("raw", self.node(child)))
                current = [escape(child.tail or "")]
            else:
                current.append(self.node(child))
                current.append(escape(child.tail or ""))
        out.append(("p", "".join(current)))
        html = []
        for kind, text in out:
            if kind == "raw":
                html.append(text)
            elif text.strip():
                html.append(f"<p>{text.strip()}</p>")
        return "".join(html)

    def blocks(self, elem) -> str:
        if elem is None:
            return ""
        return "".join(self.node(child) for child in elem)

    def text(self, elem) -> str:
        return re.sub(r"\s+", " ", "".join(elem.itertext())).strip() if elem is not None else ""


# ---------------------------------------------------------------- API page rendering

KIND_TITLES = (
    ("type", "Types"), ("enum", "Enumerations"), ("typedef", "Type aliases"),
    ("constructor", "Constructors"), ("function", "Functions"), ("protected", "Overridable methods"),
    ("variable", "Fields and constants"),
)


def is_deleted(member) -> bool:
    """Deleted functions cannot be called, so they are not listed."""
    return re.search(r"=\s*delete$", member.findtext("argsstring") or "") is not None


def member_signature(dox: DoxHtml, member: Member) -> str:
    elem = member.elem
    kind = member.kind
    name = escape(member.name)
    if kind == "function":
        template = template_params(dox, elem)
        result = dox.linked(elem.find("type"))
        params = []
        for param in elem.findall("param"):
            text = dox.linked(param.find("type"))
            if param.findtext("declname"):
                text += " " + escape(param.findtext("declname"))
            if param.findtext("array"):
                text += escape(param.findtext("array"))
            if param.find("defval") is not None:
                text += " = " + dox.linked(param.find("defval"))
            params.append(text)
        args = elem.findtext("argsstring") or ""
        tail = args[args.rfind(")") + 1:] if ")" in args else ""
        prefix = []
        if elem.get("static") == "yes" and member.owner and member.owner in {c.name for c in dox.model.classes.values()}:
            prefix.append("static")
        if elem.get("virt") in ("virtual", "pure-virtual"):
            prefix.append("virtual")
        if elem.get("explicit") == "yes":
            prefix.append("explicit")
        head = " ".join(prefix + ([result] if result else []))
        signature = f'{head} <span class="name">{name}</span>({", ".join(params)}){escape(tail)}'
        return (template + signature).strip()
    if kind == "variable":
        initializer = dox.linked(elem.find("initializer"))
        prefix = "static " if elem.get("static") == "yes" and elem.get("constexpr") != "yes" else ""
        if elem.get("constexpr") == "yes":
            prefix = "constexpr "
        args = escape(elem.findtext("argsstring") or "")
        text = f'{prefix}{dox.linked(elem.find("type"))} <span class="name">{name}</span>{args}'
        if initializer:
            text += " " + initializer
        return text
    if kind == "typedef":
        definition = elem.findtext("definition") or ""
        if definition.startswith("using"):
            return f'using <span class="name">{name}</span> = {dox.linked(elem.find("type"))}'
        return f'typedef {dox.linked(elem.find("type"))} <span class="name">{name}</span>{escape(elem.findtext("argsstring") or "")}'
    if kind == "enum":
        strong = " class" if elem.get("strong") == "yes" else ""
        base = dox.linked(elem.find("type"))
        return f'enum{strong} <span class="name">{name}</span>' + (f" : {base}" if base else "")
    return f'<span class="name">{name}</span>'


def template_params(dox: DoxHtml, elem) -> str:
    params = elem.find("templateparamlist")
    if params is None:
        return ""
    items = []
    for param in params.findall("param"):
        text = dox.linked(param.find("type"))
        if param.findtext("declname"):
            text += " " + escape(param.findtext("declname"))
        if param.find("defval") is not None:
            text += " = " + dox.linked(param.find("defval"))
        items.append(text)
    return f'template&lt;{", ".join(items)}&gt;<br>'


SIMPLESECT_TITLES = {
    "note": "Note", "warning": "Warning", "pre": "Precondition", "post": "Postcondition",
    "attention": "Attention", "remark": "Remark", "since": "Since", "deprecated": "Deprecated",
    "invariant": "Invariant", "par": "",
}


def member_details(dox: DoxHtml, member: Member, extra: str) -> str:
    elem = member.elem
    brief = dox.blocks(elem.find("briefdescription"))
    detail_elem = elem.find("detaileddescription")
    detail = dox.blocks(detail_elem)
    parts = [brief, detail]
    params, returns, notes, see = [], [], [], []
    if detail_elem is not None:
        for plist in detail_elem.iter("parameterlist"):
            for item in plist.findall("parameteritem"):
                names = ", ".join(escape("".join(n.itertext())) for n in item.iter("parametername"))
                params.append((plist.get("kind"), names, dox.blocks(item.find("parameterdescription"))))
        for sect in detail_elem.iter("simplesect"):
            kind = sect.get("kind")
            body = dox.blocks(sect)
            if kind == "return":
                returns.append(body)
            elif kind == "see":
                see.append(body)
            elif kind in SIMPLESECT_TITLES:
                title = SIMPLESECT_TITLES[kind] or dox.text(sect.find("title"))
                notes.append((title, body))
    if member.kind == "function" and not params and elem.findall("param"):
        pass
    if params:
        rows = "".join(
            f"<tr><td><code>{names}</code></td><td>{body}</td></tr>" for kind, names, body in params)
        heading = "Parameters"
        parts.append(f'<div class="table-wrap"><table class="params"><thead><tr><th>{heading}</th><th></th></tr></thead><tbody>{rows}</tbody></table></div>')
    for body in returns:
        parts.append(f'<div class="returns"><span class="label">Returns</span> {strip_p(body)}</div>')
    for title, body in notes:
        css = "warning" if title in ("Warning", "Attention", "Deprecated") else "note"
        parts.append(f'<blockquote class="callout {css}"><p><strong>{escape(title)}:</strong> {strip_p(body)}</p></blockquote>')
    if member.kind == "enum":
        rows = []
        for value in elem.findall("enumvalue"):
            init = escape((value.findtext("initializer") or "").lstrip("= ").strip())
            desc = dox.blocks(value.find("briefdescription")) + dox.blocks(value.find("detaileddescription"))
            rows.append(f"<tr><td><code>{escape(value.findtext('name'))}</code></td><td><code>{init}</code></td><td>{desc}</td></tr>")
        parts.append('<div class="table-wrap"><table class="values"><thead><tr><th>Value</th><th></th><th>Meaning</th></tr></thead>'
                     f'<tbody>{"".join(rows)}</tbody></table></div>')
    if see:
        parts.append(f'<p class="see"><span class="label">See also</span> {" ".join(strip_p(s) for s in see)}</p>')
    parts.append(extra)
    if not member.documented:
        parts.append('<p class="undocumented">No description yet.</p>')
    return "".join(p for p in parts if p)


def strip_p(html: str) -> str:
    html = html.strip()
    if html.startswith("<p>") and html.endswith("</p>") and html.count("<p>") == 1:
        return html[3:-4]
    return html


def short_brief(dox: DoxHtml, elem) -> str:
    return strip_p(dox.blocks(elem.find("briefdescription"))) if elem is not None else ""


def member_rows(dox: DoxHtml, members) -> str:
    rows = []
    for member in members:
        sig = member_signature(dox, member)
        sig = sig.replace(f'<span class="name">{escape(member.name)}</span>',
                          f'<a class="name" href="#{member.anchor}">{escape(member.name)}</a>', 1)
        rows.append(f'<tr><td class="sig"><code>{sig}</code></td><td>{short_brief(dox, member.elem)}</td></tr>')
    return '<div class="table-wrap"><table class="members"><tbody>' + "".join(rows) + "</tbody></table></div>"


def member_kind_key(member: Member) -> str:
    kind = member.kind
    if kind == "function" and member.elem.get("prot") == "protected":
        return "protected"
    if kind == "function":
        owner = member.owner.split("::")[-1] if member.owner else ""
        if owner and member.name.lstrip("~") == owner.split("<")[0]:
            return "constructor"
        return "function"
    if kind in ("enum", "typedef", "variable"):
        return kind
    return "function"


def members_html(dox: DoxHtml, members, extras: dict, page: Page, owner: str) -> str:
    groups: dict = {}
    for member in members:
        groups.setdefault(member_kind_key(member), []).append(member)
    summary, details = [], []
    for key, title in KIND_TITLES:
        group = groups.get(key)
        if not group:
            continue
        if key == "function" and owner:
            title = "Methods"
        anchor = slugify(title)
        summary.append(f'<h2 id="{anchor}">{title}</h2>' + member_rows(dox, group))
        page.toc.append((2, anchor, title))
    for key, title in KIND_TITLES:
        for member in groups.get(key, []):
            extra = extras.pop(member.name, "") if member.name in extras else ""
            sig = member_signature(dox, member)
            details.append(
                f'<section class="member" id="{member.anchor}"><h3><a class="anchor" href="#{member.anchor}">{escape(member.name)}</a></h3>'
                f'<pre class="signature"><code>{sig}</code></pre>{member_details(dox, member, extra)}</section>')
            label = f"{owner}::{member.name}" if owner else member.name
            page.search.append({"t": label, "u": f"{page.out}#{member.anchor}", "k": member.kind,
                                "d": dox.text(member.elem.find("briefdescription"))[:140]})
    if details:
        page.toc.append((2, "details", "Member details"))
        return "".join(summary) + '<h2 id="details">Member details</h2>' + "".join(details)
    return "".join(summary)


def supplement(renderer: Renderer, page: Page, path: Path) -> tuple[str, dict]:
    """Optional hand-written Markdown for a generated page.

    The part before the first '## Member: name' heading follows the generated
    description; each '## Member: name' block is added to that member."""
    if not path.is_file():
        return "", {}
    meta, text = read_front_matter(path)
    page.source = path
    page.markdown = text
    chunks = re.split(r"^## Member: *(\S+) *$", text, flags=re.M)
    intro = renderer.render(page, chunks[0])
    extras = {}
    for index in range(1, len(chunks), 2):
        extras[chunks[index]] = renderer.render(page, chunks[index + 1])
    if meta.get("summary"):
        page.summary = meta["summary"]
    return intro, extras


def class_page(model: ApiModel, renderer: Renderer, info: ClassInfo) -> Page:
    short = re.sub(r"^(blit|sdk)::", "", info.name)
    page = Page(out=info.page, title=short, section="api", module=info.module.slug, kind="class")
    dox = DoxHtml(model, page.out)
    elem = info.elem
    head = [f'<p class="kind">{info.kind} <code>{escape(info.name)}</code>'
            f' in <a href="{rel_url(page.out, info.module.headers[info.header].page)}"><code>{escape(info.header)}</code></a></p>']
    bases = [dox.linked(b) if b.get("refid") is None else dox.link(b.get("refid"), escape(b.text or ""))
             for b in elem.findall("basecompoundref") if b.get("prot") == "public"]
    if bases:
        head.append(f'<p class="kind">Inherits {", ".join(bases)}</p>')
    template = template_params(dox, elem)
    if template:
        head.append(f'<pre class="signature"><code>{template.replace("<br>", "")}</code></pre>')
    page.summary = dox.text(elem.find("briefdescription"))
    description = dox.blocks(elem.find("briefdescription")) + dox.blocks(elem.find("detaileddescription"))
    if not description:
        description = '<p class="undocumented">No description yet.</p>'
    intro, extras = supplement(renderer, page, SRC / "api" / info.module.slug / (Path(info.page).stem + ".md"))
    nested = [model.classes[c.get("refid")] for c in elem.findall("innerclass") if c.get("refid") in model.classes]
    nested_html = ""
    if nested:
        rows = "".join(f'<tr><td><a href="{rel_url(page.out, n.page)}"><code>{escape(n.name.split("::")[-1])}</code></a></td>'
                       f'<td>{short_brief(dox, n.elem)}</td></tr>' for n in nested)
        nested_html = f'<h2 id="nested-types">Nested types</h2><div class="table-wrap"><table class="members"><tbody>{rows}</tbody></table></div>'
        page.toc.append((2, "nested-types", "Nested types"))
    toc_intro = list(page.toc)
    page.toc = []
    body = members_html(dox, info.members, extras, page, short)
    page.toc = toc_intro + page.toc
    for name in extras:
        warn(f"{page.source.relative_to(REPO)}: '## Member: {name}' matches no member")
    page.body = "".join(head) + description + intro + nested_html + body
    page.search.insert(0, {"t": short, "u": page.out, "k": info.kind, "d": page.summary[:140]})
    return page


def header_page(model: ApiModel, renderer: Renderer, header: HeaderPage) -> Page:
    name = Path(header.path).name
    page = Page(out=header.page, title=name, section="api", module=header.module.slug, kind="header")
    dox = DoxHtml(model, page.out)
    parts = [f'<p class="kind">Header <code>{escape(header.path)}</code></p>',
             f'<pre class="signature"><code>#include "{escape(include_path(header.path))}"</code></pre>']
    page.summary = dox.text(header.brief)
    parts.append(dox.blocks(header.brief) + dox.blocks(header.detail))
    intro, extras = supplement(renderer, page, SRC / "api" / header.module.slug / (Path(header.page).stem + ".md"))
    parts.append(intro)
    if header.classes:
        rows = "".join(
            f'<tr><td><a href="{rel_url(page.out, c.page)}"><code>{escape(re.sub(r"^(blit|sdk)::", "", c.name))}</code></a></td>'
            f'<td>{short_brief(dox, c.elem)}</td></tr>' for c in sorted(header.classes, key=lambda c: c.name))
        parts.append(f'<h2 id="classes">Classes</h2><div class="table-wrap"><table class="members"><tbody>{rows}</tbody></table></div>')
        page.toc.append((2, "classes", "Classes"))
    parts.append(members_html(dox, header.members, extras, page, ""))
    for name in extras:
        warn(f"{page.source.relative_to(REPO)}: '## Member: {name}' matches no member")
    page.body = "".join(parts)
    page.search.insert(0, {"t": name, "u": page.out, "k": "header", "d": page.summary[:140]})
    return page


def include_path(header: str) -> str:
    if header.startswith("32blit/"):
        return header[len("32blit/"):]
    return header.split("/")[-1]


def module_tables(model: ApiModel, page: Page, module: Module) -> str:
    dox = DoxHtml(model, page.out)
    parts = []
    if module.classes:
        rows = "".join(
            f'<tr><td><a href="{rel_url(page.out, c.page)}"><code>{escape(re.sub(r"^(blit|sdk)::", "", c.name))}</code></a></td>'
            f'<td>{short_brief(dox, c.elem)}</td></tr>' for c in sorted(module.classes, key=lambda c: c.name.lower()))
        parts.append(f'<h2 id="classes">Classes</h2><div class="table-wrap"><table class="members"><tbody>{rows}</tbody></table></div>')
        page.toc.append((2, "classes", "Classes"))
    if module.headers:
        rows = "".join(
            f'<tr><td><a href="{rel_url(page.out, h.page)}"><code>{escape(Path(h.path).name)}</code></a></td>'
            f'<td>{strip_p(dox.blocks(h.brief)) if h.brief is not None else ""}</td></tr>'
            for h in sorted(module.headers.values(), key=lambda h: h.path))
        parts.append(f'<h2 id="headers">Headers</h2><div class="table-wrap"><table class="members"><tbody>{rows}</tbody></table></div>')
        page.toc.append((2, "headers", "Headers"))
    return "".join(parts)


def coverage(model: ApiModel) -> list:
    rows = []
    for module in MODULES:
        total = documented = 0
        missing = []
        for info in module.classes:
            total += 1
            if has_text(info.elem.find("briefdescription")) or has_text(info.elem.find("detaileddescription")):
                documented += 1
            else:
                missing.append(f"{info.header}: {info.kind} {info.name}")
            for member in info.members:
                if member.kind in ("function", "variable", "enum", "typedef"):
                    total += 1
                    if member.documented or is_special(member):
                        documented += 1
                    else:
                        missing.append(f"{member.header}: {member.owner}::{member.name}")
        for header in module.headers.values():
            for member in header.members:
                total += 1
                if member.documented:
                    documented += 1
                else:
                    owner = member.owner + "::" if member.owner else ""
                    missing.append(f"{member.header}: {owner}{member.name}")
        rows.append((module, documented, total, missing))
    return rows


def is_special(member: Member) -> bool:
    """Deleted copy operations and defaulted members need no prose."""
    args = member.elem.findtext("argsstring") or ""
    return args.endswith("=delete") or args.endswith("= delete") or args.endswith("=default")


# ---------------------------------------------------------------- layout

def nav_html(pages: list[Page], current: Page) -> str:
    out = ['<nav class="sidebar" aria-label="Site"><ul class="nav-root">']
    home = next(p for p in pages if p.out == "index.html")
    out.append(nav_link(current, home, "Home"))
    for section, title in SECTIONS:
        section_pages = sorted((p for p in pages if p.section == section and p.kind in ("page", "module")),
                               key=nav_key)
        is_open = current.section == section
        out.append(f'<li class="nav-section"><details{" open" if is_open else ""}><summary>{escape(title)}</summary><ul>')
        groups: dict = {}
        for page in section_pages:
            groups.setdefault(page.group, []).append(page)
        for group, items in groups.items():
            if group:
                out.append(f'<li class="nav-group">{escape(group)}</li>')
            for page in items:
                if page.kind == "module":
                    out.append(module_nav(pages, current, page))
                else:
                    out.append(nav_link(current, page))
        out.append("</ul></details></li>")
    out.append("</ul></nav>")
    return "".join(out)


def nav_link(current: Page, page: Page, label: str = "") -> str:
    label = label or page.nav_title or page.title
    css = ' class="current"' if page.out == current.out else ""
    aria = ' aria-current="page"' if page.out == current.out else ""
    return f'<li><a{css}{aria} href="{rel_url(current.out, page.out)}">{escape(label)}</a></li>'


def module_nav(pages: list[Page], current: Page, module_page: Page) -> str:
    children = [p for p in pages if p.module == module_page.module and p.kind in ("class", "header")]
    if not children:
        return nav_link(current, module_page)
    is_open = current.module == module_page.module
    classes = sorted((p for p in children if p.kind == "class"), key=lambda p: p.title.lower())
    headers = sorted((p for p in children if p.kind == "header"), key=lambda p: p.title.lower())
    css = ' class="current"' if module_page.out == current.out else ""
    out = [f'<li class="nav-module"><details{" open" if is_open else ""}><summary>'
           f'<a{css} href="{rel_url(current.out, module_page.out)}">{escape(module_page.nav_title or module_page.title)}</a></summary><ul>']
    if is_open:
        if classes:
            out.append('<li class="nav-group">Classes</li>')
            out.extend(nav_link(current, p) for p in classes)
        if headers:
            out.append('<li class="nav-group">Headers</li>')
            out.extend(nav_link(current, p) for p in headers)
    else:
        out.append(f'<li class="nav-more"><a href="{rel_url(current.out, module_page.out)}">{len(classes)} classes, {len(headers)} headers</a></li>')
    out.append("</ul></details></li>")
    return "".join(out)


def toc_html(page: Page) -> str:
    if len(page.toc) < 2:
        return ""
    items = "".join(f'<li class="toc-{level}"><a href="#{anchor}">{escape(text)}</a></li>'
                    for level, anchor, text in page.toc)
    return f'<aside class="toc" aria-label="On this page"><p class="toc-title">On this page</p><ul>{items}</ul></aside>'


def breadcrumbs(pages_by_out: dict, page: Page) -> str:
    crumbs = []
    if page.section:
        title = dict(SECTIONS)[page.section]
        index = pages_by_out.get(f"{page.section}/index.html")
        if index and index is not page:
            crumbs.append(f'<a href="{rel_url(page.out, index.out)}">{escape(title)}</a>')
        else:
            crumbs.append(escape(title))
    if page.module and page.kind in ("class", "header"):
        module = pages_by_out.get(f"api/{page.module}.html")
        if module:
            crumbs.append(f'<a href="{rel_url(page.out, module.out)}">{escape(module.title)}</a>')
    if not crumbs:
        return ""
    return '<p class="breadcrumbs">' + " / ".join(crumbs) + "</p>"


def layout(page: Page, pages: list[Page], pages_by_out: dict) -> str:
    root = posixpath.relpath(".", posixpath.dirname(page.out) or ".")
    root = "" if root == "." else root + "/"
    summary = f'<p class="lead">{escape(page.summary)}</p>' if page.summary and page.kind == "page" else ""
    return f"""<!DOCTYPE html>
<html lang="en" data-root="{root}">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>{escape(page.title)} | {SITE_TITLE}</title>
<script>try{{var t=localStorage.getItem("theme");}}catch(e){{}}document.documentElement.dataset.theme=t||(matchMedia("(prefers-color-scheme: dark)").matches?"dark":"light");</script>
<link rel="stylesheet" href="{root}assets/site.css">
<link rel="stylesheet" href="{root}assets/code.css">
</head>
<body>
<header class="topbar">
<button class="nav-toggle" type="button" aria-label="Show navigation">&#9776;</button>
<a class="brand" href="{root}index.html">{SITE_TITLE} <span>documentation</span></a>
<div class="search"><input id="search" type="search" placeholder="Search (press /)" autocomplete="off" aria-label="Search the documentation"><ul id="search-results" hidden></ul></div>
<button class="theme-toggle" type="button" aria-label="Switch between light and dark theme"><span class="light-label">Dark</span><span class="dark-label">Light</span></button>
</header>
<div class="layout">
{nav_html(pages, page)}
<main id="content">
{breadcrumbs(pages_by_out, page)}<h1>{escape(page.title)}</h1>
{summary}{page.body}
</main>
{toc_html(page)}
</div>
<script src="{root}assets/search_index.js"></script>
<script src="{root}assets/site.js"></script>
</body>
</html>
"""


# ---------------------------------------------------------------- snippets

SNIPPET_INCLUDES = ("32blit", "libs/world", "libs/game_scene", "libs/three_d", "libs/bridge", "3rd-party")


CHAIN_FUNCTION = re.compile(r"^[^=;{}]*?\b([A-Za-z_]\w*)\s*\([^;{]*\)\s*(const\s*)?\{")
CHAIN_STRUCT = re.compile(r"^\s*(struct|class|enum)\s+(?:class\s+)?([A-Za-z_]\w*)")
CHAIN_VARIABLE = re.compile(r"\b([A-Za-z_]\w*)\s*(\[[^\]]*\]\s*)?(=|;|\{|\()")


def chain_items(code: str, first_line: int) -> list:
    """Split a chained block into top-level declarations: (kind, key, text, line).

    Comments and blank lines between declarations are dropped; braces are counted to find where
    each function, struct or variable ends."""
    items = []
    current: list[str] = []
    start = 0
    depth = 0
    for number, text in enumerate(code.splitlines()):
        stripped = text.strip()
        if not current and (not stripped or stripped.startswith("//") or stripped.startswith("#include")):
            continue
        if not current:
            start = first_line + number
        current.append(text)
        depth += text.count("{") - text.count("}")
        if depth == 0 and (stripped.endswith(";") or stripped.endswith("}") or stripped.startswith("#")):
            body = "\n".join(current)
            struct = CHAIN_STRUCT.match(body)
            function = CHAIN_FUNCTION.match(body)
            variable = CHAIN_VARIABLE.search(body)
            if struct:
                items.append(("type", struct.group(2), body, start))
            elif function:
                items.append(("function", function.group(1), body, start))
            else:
                items.append(("variable", variable.group(1) if variable else body, body, start))
            current = []
    if current:
        items.append(("variable", "\n".join(current), "\n".join(current), start))
    return items


def chain_unit(blocks: list) -> str:
    """Merge the blocks of one chain into a single program, as a reader's file grows page by page.

    A later definition with the same name replaces the earlier one in place. Types and variables
    come first, then a prototype for every function, then the functions, so the order in which
    a tutorial introduces functions does not matter to the check."""
    merged: dict = {}
    for source, line, code in blocks:
        for kind, key, text, start in chain_items(code, line):
            merged[(kind == "function", key)] = (kind, text, source, start)
    data = [value for value in merged.values() if value[0] != "function"]
    functions = [value for value in merged.values() if value[0] == "function"]
    prototypes = [text[:text.index("{")].rstrip() + ";" for _, text, _, _ in functions]
    parts = [f'#line {start} "{source.relative_to(REPO).as_posix()}"\n{text}' for _, text, source, start in data]
    parts.extend(prototypes)
    parts.extend(f'#line {start} "{source.relative_to(REPO).as_posix()}"\n{text}' for _, text, source, start in functions)
    return "\n".join(parts)


def collect_snippets(pages: list[Page]) -> dict:
    """Write every ```cpp block from Markdown pages into one translation unit per module or section.

    Each block is wrapped in its own namespace, so blocks must be self-contained: they may use anything
    from 32blit.hpp and must #include any other SDK header. Mark a block ```cpp nocompile to skip it.
    Blocks marked ```cpp chain=name are compiled together, across pages in nav order, as one program
    (see chain_unit), for tutorials that build one file step by step."""
    target = BUILD / "snippets"
    if target.exists():
        shutil.rmtree(target)
    target.mkdir(parents=True)
    units: dict[str, list] = {}
    chains: dict[tuple, list] = {}
    for page in sorted(pages, key=nav_key):
        if page.source is None or not page.markdown:
            continue
        unit = page.module or page.section or "home"
        for match in re.finditer(r"^```(cpp|c\+\+)([^\n]*)\n(.*?)^```", page.markdown, flags=re.S | re.M):
            if "nocompile" in match.group(2):
                continue
            line = page.markdown[:match.start()].count("\n") + 2
            chain = re.search(r"\bchain=(\S+)", match.group(2))
            if chain:
                chains.setdefault((unit, chain.group(1)), []).append((page.source, line, match.group(3)))
            else:
                units.setdefault(unit, []).append((page.source, line, match.group(3)))
    counts = {unit: len(snippets) for unit, snippets in units.items()}
    for (unit, name), blocks in chains.items():
        includes = "".join(text + "\n" for _, _, code in blocks for text in code.splitlines()
                           if text.startswith("#include"))
        units.setdefault(unit, []).append((None, 0, includes + chain_unit(blocks)))
        counts[unit] = counts.get(unit, 0) + len(blocks)
    files = {}
    for unit, snippets in units.items():
        parts = ["// Generated by build_site.py --check-snippets. Do not edit.\n", '#include "32blit.hpp"\n']
        for number, (source, line, code) in enumerate(snippets, 1):
            lines = code.splitlines()
            parts.extend(text + "\n" for text in lines if text.startswith("#include"))
            body = "\n".join("" if text.startswith("#include") else text for text in lines)
            if source is None:
                parts.append(f"namespace snippet_{number} {{\n{body}\n}}\n")
            else:
                name = source.relative_to(REPO).as_posix()
                parts.append(f'namespace snippet_{number} {{\n#line {line} "{name}"\n{body}\n}}\n')
        files[unit] = target / f"{unit}.cpp"
        files[unit].write_text("".join(parts), encoding="utf-8", newline="\n")
    print(f"snippets: {sum(counts.values())} blocks in {len(units)} units -> {target.relative_to(REPO)}")
    return {unit: (path, counts[unit]) for unit, path in files.items()}


def compile_snippets(files: dict) -> None:
    """Syntax-check each snippet unit with MSVC (cl /Zs), as the editor build compiles game code."""
    vswhere = Path(os.environ.get("ProgramFiles(x86)", "C:/Program Files (x86)")) / "Microsoft Visual Studio/Installer/vswhere.exe"
    if not vswhere.is_file():
        warn("--check-snippets: MSVC not found (vswhere.exe missing); snippets written but not compiled")
        return
    install = subprocess.run([str(vswhere), "-latest", "-property", "installationPath"],
                             capture_output=True, text=True).stdout.strip()
    vcvars = Path(install) / "VC/Auxiliary/Build/vcvars64.bat"
    json_include = next(REPO.glob("examples/*/build-windows/_deps/nlohmann_json-src/include"), None)
    if json_include is None:
        warn("--check-snippets: the nlohmann/json headers were not found, because no example has been built in this checkout; "
             "snippets written but not compiled. Configure one first, for example: cd examples/garden-walk && cmake --preset windows")
        return
    includes = [REPO / path for path in SNIPPET_INCLUDES] + [json_include]
    flags = "/nologo /Zs /std:c++17 /EHsc /permissive- /W3 /DWIN32 /DBLIT_SCENE_3D=1 " + " ".join(
        f'/I"{path}"' for path in includes)
    for unit, (path, count) in sorted(files.items()):
        command = f'call "{vcvars}" >nul && cl {flags} "{path}"'
        result = subprocess.run(f'cmd /d /s /c "{command}"', capture_output=True, text=True, cwd=REPO)
        # Errors count wherever they are; warnings only in the documentation's own code.
        errors = [line for line in result.stdout.splitlines()
                  if ": error" in line or ": fatal error" in line or (": warning" in line and line.startswith("docs/site/src"))]
        status = "ok" if result.returncode == 0 and not errors else "FAILED"
        print(f"  {unit:<12} {count:>3} snippets  {status}")
        for line in errors:
            warn("snippet: " + line.strip())


# ---------------------------------------------------------------- build

def section_index(section: str, title: str, pages: list[Page]) -> Page:
    items = sorted((p for p in pages if p.section == section and p.kind in ("page", "module")),
                   key=nav_key)
    rows = "".join(f'<tr><td><a href="{p.out.split("/", 1)[1]}">{escape(p.title)}</a></td><td>{escape(p.summary)}</td></tr>'
                   for p in items)
    body = f'<div class="table-wrap"><table class="members"><tbody>{rows}</tbody></table></div>'
    return Page(out=f"{section}/index.html", title=title, section=section, order=0, body=body, kind="index")


def build() -> int:
    check_snippets = "--check-snippets" in sys.argv[1:]
    run_doxygen()
    model = ApiModel()
    model.load()

    pages: list[Page] = []
    index_md = SRC / "index.md"
    home = page_from_markdown(index_md, "")
    home.out = "index.html"
    pages.append(home)
    for section, _ in SECTIONS:
        folder = SRC / section
        if not folder.is_dir():
            continue
        # API subfolders hold class and header supplements, not pages.
        for path in sorted(folder.glob("*.md") if section == "api" else folder.rglob("*.md")):
            page = page_from_markdown(path, section)
            if section == "api":
                slug = path.stem
                module = next((m for m in MODULES if m.slug == slug), None)
                if module is not None:
                    page.kind = "module"
                    page.module = slug
            pages.append(page)
    for module in MODULES:
        if not (SRC / "api" / f"{module.slug}.md").is_file():
            warn(f"docs/site/src/api/{module.slug}.md: missing module overview")

    renderer = Renderer(model.symbols, set())
    generated: list[Page] = []
    page_paths = {p.out for p in pages}
    for module in MODULES:
        page_paths.update(c.page for c in module.classes)
        page_paths.update(h.page for h in module.headers.values())
    for section, title in SECTIONS:
        page_paths.add(f"{section}/index.html")
    renderer.page_paths = page_paths

    for page in pages:
        page.body = renderer.render(page, page.markdown)
        if page.kind == "module":
            module = next(m for m in MODULES if m.slug == page.module)
            page.body += module_tables(model, page, module)
    for module in MODULES:
        for info in module.classes:
            generated.append(class_page(model, renderer, info))
        for header in module.headers.values():
            generated.append(header_page(model, renderer, header))
    pages.extend(generated)
    for section, title in SECTIONS:
        if not any(p.out == f"{section}/index.html" for p in pages):
            pages.append(section_index(section, title, pages))

    rows = coverage(model)
    api_index = next((p for p in pages if p.out == "api/index.html"), None)
    if api_index is not None and model.loaded:
        table = "".join(
            f'<tr><td><a href="{m.slug}.html">{escape(m.title)}</a></td><td class="num">{d}</td><td class="num">{t}</td>'
            f'<td class="num">{(100 * d // t) if t else 100}%</td></tr>' for m, d, t, _ in rows)
        api_index.body += ('<h2 id="coverage">Documentation coverage</h2><p>Public members with a header comment, '
                           'counted from the Doxygen output of this build.</p><div class="table-wrap"><table class="coverage">'
                           '<thead><tr><th>Module</th><th>Documented</th><th>Public</th><th></th></tr></thead>'
                           f'<tbody>{table}</tbody></table></div>')
        api_index.toc.append((2, "coverage", "Documentation coverage"))

    if OUT.exists():
        shutil.rmtree(OUT)
    (OUT / "assets").mkdir(parents=True)
    pages_by_out = {p.out: p for p in pages}
    if len(pages_by_out) != len(pages):
        seen = set()
        for page in pages:
            if page.out in seen:
                warn(f"two pages write {page.out}")
            seen.add(page.out)
    for page in pages:
        target = OUT / page.out
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text(layout(page, pages, pages_by_out), encoding="utf-8", newline="\n")

    for name in ("site.css", "site.js"):
        shutil.copyfile(THEME / name, OUT / "assets" / name)
    light = HtmlFormatter(style="friendly").get_style_defs('html[data-theme="light"] .hl')
    dark = HtmlFormatter(style="github-dark").get_style_defs('html[data-theme="dark"] .hl')
    code_css = "\n".join(line for line in (light + "\n" + dark).splitlines()
                         if "background" not in line or " .hl .hll" in line)
    (OUT / "assets" / "code.css").write_text(code_css + "\n", encoding="utf-8", newline="\n")
    if (SRC / "images").is_dir():
        shutil.copytree(SRC / "images", OUT / "images")

    index = []
    for page in pages:
        kind = {"class": "class", "header": "header", "module": "module"}.get(page.kind, dict(SECTIONS).get(page.section, "page"))
        if page.kind not in ("class", "header"):
            index.append({"t": page.title, "u": page.out, "k": kind, "d": page.summary[:140]})
            if page.kind in ("page", "module"):
                for level, anchor, text in page.toc:
                    if level == 2:
                        index.append({"t": text, "u": f"{page.out}#{anchor}", "k": "section", "d": page.title})
        index.extend(page.search)
    (OUT / "assets" / "search_index.js").write_text(
        "window.SEARCH_INDEX=" + json.dumps(index, separators=(",", ":"), ensure_ascii=False) + ";\n",
        encoding="utf-8", newline="\n")

    BUILD.mkdir(parents=True, exist_ok=True)
    with open(BUILD / "undocumented.txt", "w", encoding="utf-8", newline="\n") as report:
        for module, documented, total, missing in rows:
            report.write(f"# {module.slug}: {documented}/{total}\n")
            report.writelines(line + "\n" for line in sorted(missing))
    if check_snippets:
        compile_snippets(collect_snippets(pages))

    print(f"{len(pages)} pages, {len(index)} search entries -> {OUT.relative_to(REPO)}")
    if model.loaded:
        print("coverage (documented/public):")
        for module, documented, total, _ in rows:
            print(f"  {module.slug:<12} {documented:>5}/{total:<5}")
    for message in warnings:
        print("warning:", message)
    return 1 if warnings else 0


if __name__ == "__main__":
    sys.exit(build())
