---
title: Audio cues
order: 80
summary: Create an audio cue file that gives WAV files short IDs, and audition them in the desktop editor.
---

An audio cue file (`.audio.json`) maps short cue IDs, such as `menu_focus`, to WAV files in the project. Game code plays a cue by its ID, so you can change the sound without changing code.

## Create a cue file

Open **Audio** (dock **+** > **Audio**) and click **+**, or choose **File > New > Audio cue file...**. Keep or change the suggested path (by default in `assets/audio/`) and click **Create**. The new file is empty and opens in **Audio**.

Put WAV files anywhere in the project; `assets/audio/` is the usual place.

## Edit cues

| Control | Action |
| --- | --- |
| **Cue** | Choose an existing cue to edit. |
| **New Cue** | Start a new cue. |
| **Cue ID** | The name game code uses. It must be unique in the file. |
| **WAV** | Choose a project WAV. **Refresh WAV Files** rescans the project. |
| **Play Preview**, **Stop** | Listen to the chosen WAV (desktop editor only). |
| **Add Cue** | Add the new cue. |
| **Remove Cue** | Delete the chosen cue. |

A change to an existing cue applies when you choose a WAV, or when you press <kbd>Enter</kbd> or leave **Cue ID**. Each change, including **Remove Cue**, is one undo step. Choose **File > Save Audio Cues** (or **Save** at the top of the tab) to write the file. **Show Text** shows the file as JSON; **Show Cues** returns.

## Use cues in a game

Load the file with `sdk::AudioCues` and play a cue by ID:

```cpp
#include "game_scene.hpp"
#include "audio_cues.hpp"

sdk::GameScene game;
sdk::AudioCues menu_audio;
bool audio_ready = false;

void load_audio() {
  audio_ready = menu_audio.load("assets/audio/cues.audio.json", game);
}

void play_focus_sound() {
  if(audio_ready) {
    menu_audio.play("menu_focus");
  }
}
```

Relaunch the game after you save the cue file. Effects can also play cues on their timeline.
