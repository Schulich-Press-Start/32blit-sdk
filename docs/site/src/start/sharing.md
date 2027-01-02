---
title: Sharing your game
order: 25
summary: What to give to other people, the licence file that the build makes for you, and how to credit art and sounds.
---

A game you share contains work by other people: the SDK, and the libraries it uses. Their licences let you share and sell your game. Most of them ask for one thing: that their licence text goes with it. The build does that for you.

> Note: This page is general guidance, not legal advice.

## Make the folder to share

1. Build and install a Release version, as in [Release builds](building.md#release-builds).
2. Open the `dist/bin` folder. It has the game, its DLL files, the `data` folder and `LICENSES.txt`.
3. Put the whole folder in a ZIP file and share that.

People start the game with a double-click on its `.exe`. It needs no options: the window fits the game's screen, also in 3D.

Do not share the Debug build: other computers do not have the files it needs.

## LICENSES.txt

Every build writes `LICENSES.txt` next to the game. It has the licence of the SDK and the notices of the libraries that this game really contains. A game without 3D does not list the 3D renderer, and a game for a handheld does not list the desktop libraries.

Keep the file with the game. You do not have to edit it, and a change you make there is lost at the next build.

- **Desktop:** it is in the same folder as the `.exe`, also in `dist/bin`.
- **Linux handhelds:** it is next to the game's program. Copy it to the device or into the download together with the game.
- **`.blit` and `.uf2` files:** the file is next to the game file, not inside it. Share both, or put the text on the page where people download your game.
- **Browser:** it is next to the `.html` file. Upload it too.

The file needs CMake 3.19 or newer. An older CMake builds the game without it; then share `LICENSE` and `THIRD_PARTY_NOTICES.md` from the SDK folder instead.

## Credit your art and sounds

The build cannot know where your pictures, sounds, music, models and fonts come from. Write it down yourself:

1. Make a text file named `CREDITS.txt` in the project folder, next to `blit-project.json`.
2. For each thing you did not make, write its name, who made it, where you got it and its licence. Copy the licence text too if the licence asks for it.
3. Build. The text is added to the end of `LICENSES.txt`.

```text
Forest theme: music by A. Composer, https://example.com/forest, CC BY 4.0
Tree sprites: B. Artist, https://example.com/trees, CC0
Everything else: made by our team
```

Without a `CREDITS.txt` nothing is added.

Check a licence before you use something:

- **CC0 and public domain:** you can use it freely. A credit is still kind.
- **CC BY:** you must name the author.
- **Licences with NC:** not for games that you sell.
- **No licence at all:** you may not use it without asking the author.

## Games built with MSYS2

With MSYS2, some DLL files next to the game come from MSYS2 packages, such as the image libraries. `LICENSES.txt` does not list those. Their licences are in the `ucrt64/share/licenses` folder of MSYS2: copy the ones that belong to your DLL files. A build with Visual Studio does not have these files.
