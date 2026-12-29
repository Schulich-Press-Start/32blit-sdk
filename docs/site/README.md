# Developer documentation site

Source Markdown lives in `docs/site/src/`, the generated static site in
`docs/site/html/`. Build it with one command from the repository root:

```
python docs/site/build_site.py
```

The script lists its pinned Python dependencies at the top. It runs Doxygen
with `docs/site/Doxyfile` when Doxygen is installed (otherwise it reuses the
XML already in `docs/site/build/xml/`) and writes HTML that opens directly from
the filesystem (no web server needed). Open `docs/site/html/index.html`.

## Folder layout

| Folder | Nav section | Owner |
| --- | --- | --- |
| `src/index.md` | Home page | DocsAPI |
| `src/start/` | Getting started | DocsAPI |
| `src/api/` | SDK API reference (overview pages, merged with Doxygen output) | DocsAPI |
| `src/editor/` | Editor manual (`src/editor/tutorials/` for step-by-step tutorials) | DocsEditor |
| `src/images/` | Images (`src/images/editor/` for editor screenshots) | per folder |

The output mirrors the source: `src/editor/viewport.md` becomes
`html/editor/viewport.html`, `src/editor/tutorials/input-actions.md` becomes
`html/editor/tutorials/input-actions.html`, and `src/images/` is copied to
`html/images/`.

### Subfolders and the Tutorials group

Pages in a subfolder of a section (except `src/api/`, which holds class and
header supplements) are part of that section. Each subfolder becomes one nav
group named after the folder, so `src/editor/tutorials/` appears as
**Tutorials**. Subfolder groups come after the section's top-level pages, in
the nav and on the section index. Inside the group, pages sort by `order`,
then title; the `group` front matter key is ignored for them.

Links and images in a subfolder page are relative to that page, so they need
one more `../`: `[Input bindings](../input.md)` and
`![Alt text](../../images/editor/tut-input/capture-space.png)`. Put each
tutorial's screenshots in its own folder under `src/images/editor/`.

## Front matter

Every page starts with a front matter block. Only `title` is required.

```
---
title: Viewport and camera
order: 30
group: Panels
summary: Moving around the scene view and framing selected objects.
---
```

| Key | Meaning |
| --- | --- |
| `title` | Page title. Used for the `<h1>`, the nav entry and search results. Do not repeat it as a `#` heading in the body. |
| `order` | Integer sort key inside the section (and inside the group). Pages without `order` sort after numbered pages, by title. Leave gaps (10, 20, 30). |
| `group` | Optional sub-heading in the left nav inside the section (for example `Panels`, `Workflows`). Groups are ordered by the lowest `order` of their pages. |
| `summary` | One sentence. Shown on section index pages and in search results. |
| `nav_title` | Optional shorter label for the nav. Defaults to `title`. |

Values are single-line `key: value` pairs (no nested YAML, no quotes needed).

## Writing conventions

- Body headings start at `##` (the page title is the only `<h1>`).
  `##` and `###` headings get anchors and appear in the page outline.
- Plain clear sentences. No em dashes or en dashes in prose: use commas,
  colons, parentheses or separate sentences. No marketing language.
- Code: fenced blocks with a language (` ```cpp `, ` ```json `, ` ```text `).
  Tutorial C++ uses named functions, no lambdas, no ternaries.
- `python docs/site/build_site.py --check-snippets` compiles every ` ```cpp `
  block. A block must be self-contained (its own `#include` lines and
  declarations), unless it is marked ` ```cpp nocompile ` or
  ` ```cpp chain=NAME `. All blocks with the same chain name, across pages in
  nav order, are compiled together as one program; a later function, struct or
  variable with the same name replaces the earlier one. Tutorials that grow one
  `game.cpp` step by step (`src/start/first-game/`) use this, so each step
  shows only the function it adds or replaces.
- Images may be PNG or, for short clips of a running game, looping GIF.
- Callouts: a blockquote whose first word is `Note:`, `Tip:` or `Warning:`
  is styled as a callout box.

  ```
  > Note: The preview uses the same renderer as the device build.
  ```

- Keyboard keys: `<kbd>Ctrl</kbd>+<kbd>S</kbd>`.
- Menu paths: write them as **View > Viewport resolution** (bold, `>` between items).

## Images

Put editor screenshots in `src/images/editor/` and reference them with a
path relative to the Markdown file:

```
![The scene view with a selected sprite](../images/editor/scene-view.png)
```

Alt text is required (it is also used as the caption). Use PNG (or a looping GIF for a running game), capture at a
consistent window size, and crop to the relevant panel where useful.

## Cross links

- Another page: a relative Markdown link to the `.md` file, for example
  `[Building](../start/building.md)` or `[Scenes](scenes.md#layers)`.
  The generator rewrites `.md` to `.html`.
- An API symbol: double square brackets with the qualified or unqualified
  name, optionally with link text after a `|`:
  `[[blit::Surface]]`, `[[Surface::sprite]]`, `[[world::World|the World class]]`.
  Unknown names are reported as build warnings.
