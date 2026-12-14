---
title: Your first game
order: 10
summary: Build Slime Dodge, a small complete arcade game, from an empty project to a finished game with a menu, sound and a saved high score.
---

This tutorial builds one small, complete game from an empty project: **Slime Dodge**. You walk a character around a walled arena, pick up coins and dodge the slimes that slide in from every side. When a slime touches you the round ends, a menu offers another go, and the best score is kept between runs.

![The finished game being played: the player dodges slimes and collects coins, and the coin count goes up](../../images/start/first-game/finished-game.gif)

The game is small on purpose, but it uses the same pieces as a bigger one. On the way you will:

- create a project in the editor and add art to it;
- import sprites and give them animated clips;
- paint a tilemap with a solid wall;
- make prefabs and create entities from them while the game runs;
- move the player with named input actions;
- use collision categories and masks to tell what the player touched;
- show the score and a menu, and restart the game;
- play sound effects and save a high score.

## Before you start

You need the desktop editor on Windows, CMake and a C++ compiler for **Build & Run**. [Getting started](../getting-started.md) and [Building on Windows](../building.md) explain how to set them up. You should know a little C++: functions, `if`, `for` loops, variables and structs. The game is about 300 lines of code, all in `game.cpp`, and each part shows every function you add or change in full.

## The art

Download [slime-dodge-art.zip](../../images/start/first-game/slime-dodge-art.zip). It holds the sprite sheets, the tiles and two sound effects used in this tutorial. You extract it into your project in [Setting up the project](setting-up.md).

## The parts

| Part | What you do |
| --- | --- |
| [Setting up the project](setting-up.md) | Create the project, add the art and paint the walled arena. |
| [The player](the-player.md) | Animate the player, bind the movement keys and write the movement code. |
| [The enemy](the-enemy.md) | Name the collision categories, make the slime and coin prefabs and move slimes. |
| [The main game scene](main-game.md) | Create slimes and coins while the game runs, react to touches and keep the score. |
| [Heads up display](heads-up-display.md) | Show the score, a menu with a Play button and a game over message. |
| [Finishing up](finishing-up.md) | Add sound effects, save the high score and see where to go next. |

## The finished project

The finished game is in the SDK at `examples/first-game`. Open its folder with **File > Open Project...** to compare it with yours, or click **Build & Run** to play it.
