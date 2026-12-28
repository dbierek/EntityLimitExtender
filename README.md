# EntityLimitExtender

A mod for HITMAN World of Assassination that raises the limit on how many entity references a save can hold, from 400,000 to 2,000,000 by default.

When the game saves, it collects a reference to every entity it writes in a table with room for exactly 400,000 of them. It doesn't check if the table is full, so a mission with too many entities corrupts memory and crashes the game when it saves, which includes autosaves. Loading a save uses a table of the same size. This mod makes both tables larger, so that bigger missions can be saved and loaded.

## Installation Instructions

1. Download the latest version of [ZHMModSDK](https://github.com/OrfeasZ/ZHMModSDK) and install it.
2. Download `EntityLimitExtender-Release.zip` from the [releases](https://github.com/dbierek/EntityLimitExtender/releases) and copy `EntityLimitExtender.dll` from it to the ZHMModSDK `mods` folder (e.g. `C:\Games\HITMAN 3\Retail\mods`).
3. Run the game and once in the main menu, press the `~` key (`^` on QWERTZ layouts) and enable `EntityLimitExtender` from the menu at the top of the screen.
4. Restart the game. The limit can only be changed while the game is starting.

If you use a debug build of ZHMModSDK, use `EntityLimitExtender-Debug.zip` instead.

## Usage

**ENTITY LIMIT** in the SDK menu shows the current limit and how much of it the last save used, and lets you change it. A new limit applies after a restart. Usage is also written to the SDK console on every save, as a warning from 80% of the limit.

The limit is stored as `limit` in the `[general]` section of `mods\entitylimitextender.ini`. It can be up to 10,000,000. Each reference takes 8 bytes in the table, so the default of 2,000,000 takes 16 MB while saving or loading.

### Good to know

- **A save with more than 400,000 references needs this mod to load**, with a limit at least as high as the number of references in it. Loading it without the mod can crash the game. Anyone who plays a mission that needs the mod has to have it installed.
- The mod only raises this one limit. A very large mission can still run into other limits, such as memory.
- Turning the mod off takes effect after a restart.
- [H3-Crash-Debug-Helper](https://github.com/piepieonline/H3-Crash-Debug-Helper) also reports how many references a save uses, but it reads the count from where the game normally keeps it. With this mod the count has moved, so ignore that report and use this mod's instead.

## Game updates

The mod has no addresses in it. Each time the game starts, it works out what to change from the game's own executable, so most game updates need no update of the mod. If it finds anything it doesn't recognize, it changes nothing and says why in the SDK console and the **ENTITY LIMIT** window.

See [docs/UPDATING.md](docs/UPDATING.md) for how it works, how to check a new version of the game, and what to do when a check fails.

## Building

### 1. Clone this repository locally with all submodules.

You can either use `git clone --recurse-submodules` or run `git submodule update --init --recursive` after cloning.

### 2. Install Visual Studio (any edition).

Make sure you install the C++ and game development workloads.

### 3. Open the project in your IDE of choice.

See instructions for [Visual Studio](https://github.com/OrfeasZ/ZHMModSDK/wiki/Setting-up-Visual-Studio-for-development) or [CLion](https://github.com/OrfeasZ/ZHMModSDK/wiki/Setting-up-CLion-for-development).

To build from a Visual Studio developer command prompt:

```
cmake --preset x64-Release
cmake --build _build/x64-Release
```

## Credits

- [H3-Crash-Debug-Helper](https://github.com/piepieonline/H3-Crash-Debug-Helper) by piepieonline, which documented the limit and where the count is kept.
- [ZHMModSDK](https://github.com/OrfeasZ/ZHMModSDK) by OrfeasZ.
