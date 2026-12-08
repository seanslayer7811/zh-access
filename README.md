# ZH Access: menu speech for Command & Conquer Generals Zero Hour

Speaks the game's menus through NVDA (or the Windows voice when NVDA isn't running) and lets you use them from the keyboard.

It's a modified build of the community source code (TheSuperHackers GeneralsGameCode, from EA's GPL source release). It uses your normal Zero Hour game files.

## Keys (while any menu or popup is up)

| Key | Does |
|---|---|
| Up / Down | Previous / next item. In a list: previous / next row; past the end of the list moves on. |
| Page Up / Page Down | In a list: 10 rows up / down |
| Tab / Shift+Tab | Next / previous control, skipping plain text |
| Home / End | First / last item |
| Left / Right | Change a slider (5% steps), a drop-down, or a radio group |
| Enter / Space | Press a button, tick a check box, choose the list row (like a double click), start editing a text box |
| Escape | The screen's own Escape, else its Back or Cancel button |
| F1 | Screen name, current item and its position |
| F2 | Read all text on the screen |

Moving the mouse over an item speaks it too. New screens and popups are announced by name; a popup's message is read first.

In a text box, typing, Backspace, Left/Right, Home/End and Enter go to the game; Up/Down/Tab still move.

## What's installed in the game folder

`C:\Program Files (x86)\Steam\steamapps\common\Command & Conquer Generals - Zero Hour\`

- `generalszh.exe`: the game with the mod
- `nvdaControllerClient.dll` and `nvdaControllerClient-license.txt`: the NVDA client (from the RE6 mod)
- `launcher\launch.txt` now points at `generalszh.exe`. The original is saved as `launcher\launch.txt.before-zhaccess` (it pointed at `Game.dat`).
- `ZHAccess.log` is written next to the exe: everything spoken, each screen's item list, and a status line every 5 seconds.

To go back to the original game, copy `launch.txt.before-zhaccess` over `launch.txt`. `Game.dat` and GenTool are untouched.

GenTool (`d3d8.dll` in the game folder) only works with the original exe and crashed this build, so this build loads Windows' own `d3d8.dll` instead (change in `dx8wrapper.cpp`). The community code already has GenTool's on-screen counters built in.

## Building

`build.cmd` builds `generalszh.exe` with the VS 2022 Build Tools (x86, with the ATL/MFC component) and the portable Git in `tools\mingit`. The folder path is too long for MSVC and Git, so it maps the source to drive `W:` and builds in `%TEMP%\gzbuild` (or `BUILD_DIR`) mapped to `V:` with `subst`. Output: `V:\zh\GeneralsMD\Release\generalszh.exe`.

`tools\dumpstack\dumpstack.exe <dump> <pdb folder>` prints the call stack from a crash dump (`Documents\Command and Conquer Generals Zero Hour Data\CrashDumps`).

## Code

All in `gzsrc\Core\GameEngine`:

- `Include/GameClient/AccessSpeech.h`, `Source/GameClient/GUI/AccessSpeech.cpp`: speech worker thread, NVDA then SAPI, log.
- `Include/GameClient/MenuAccess.h`, `Source/GameClient/GUI/MenuAccess.cpp`: builds the item list from the visible windows (the popup on top if there is one, the in-game quit menu, or the shell), reading order, labels from nearby text, announcements, keys, actions.
- Hooks: `GameWindowManager::update()` (per frame), `winProcessMouseEvent` (hover), `WindowXlat.cpp` (keys before and after the window system), `GameWindowManager::winGetModalWindow()` (new accessor).

## Checked so far

- Loading screen and main menu announced; Up/Down through the main menu buttons (from the log).
- Not yet checked in the game: sub-menus, skirmish setup, options, popups, Escape, in-game quit menu.
