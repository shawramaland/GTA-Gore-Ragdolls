# GTA Gore and Ragdolls

Physical ragdolls and blood for GTA III and Vice City. Version 0.84.

> This mod shows graphic violence.

**[Download v0.84 for both games (ZIP)](https://github.com/shawramaland/GTA-Gore-Ragdolls/releases/download/v0.84/GTA-Gore-Ragdolls-v0.84.zip)** · [Install](#install) · [Controls](#keys) · [Troubleshooting](#troubleshooting)

![Vice City: gang members falling in a shootout](Pictures/vice-city.gif)

![GTA III: a rocket hits a van and the men next to it](Pictures/gta-iii.gif)

*Recorded in the games.*

- People stumble, catch themselves, hold on to walls, go down on their knees or fall, depending on where and how hard they are hit.
- Someone who is falling keeps shooting, and the bullets go where his gun really points.
- Bullet holes stay where the bullet hit. Blood runs down clothes, drips, and spreads on the ground.
- Works in free roam and in missions. Mission scripts keep control of their own people.

## Install

### 1. Check your game

Use the **classic English Windows PC 1.0** release of Vice City or GTA III. The Definitive Edition, mobile and console versions are unsupported. Changing the language in the menu does not change the executable version.

Launch the game once before modding. Close it and back up any files you plan to replace. To find your game folder, right-click the game shortcut and choose **Open file location**. Look for the executable in the table below.

### 2. Set up the ASI loader

If other ASI mods already work, keep your loader. On a clean install, download **[Ultimate ASI Loader for Win32 (x86)](https://github.com/ThirteenAG/Ultimate-ASI-Loader/releases/download/Win32-latest/dinput8-Win32.zip)**, even on 64-bit Windows. Extract **`dinput8.dll`** beside `gta-vc.exe` or `gta3.exe`. If that DLL is already there, check [the loader guide](https://github.com/ThirteenAG/Ultimate-ASI-Loader) before replacing anything.

One loader per game covers Gang Wars, Gore and Ragdolls, and Emotes. Each mod works separately. This mod needs neither CLEO nor Mod Loader.

### 3. Check the characters

- **Vice City** works with the original characters.
- **GTA III** supports the original jointed characters. A skinned character pack is optional for ragdolls.

For optional GTA III character upgrades, see [Skin and Bones 3.0](https://libertycity.net/files/gta-3/114469-skin-and-bones-v3.0-v2.0.html). Follow its own instructions for [III_Anim.asi](https://github.com/aap/iii_anim) **and the matching character models**. Back up game archives before replacing them. Launch the game once to check the character pack before adding other mods. The game, loader and character pack are separate downloads.

### 4. Copy the files

1. [Download the mod ZIP](https://github.com/shawramaland/GTA-Gore-Ragdolls/releases/download/v0.84/GTA-Gore-Ragdolls-v0.84.zip) and choose **Extract All** in Windows.
2. Find `Install` inside the extracted files. Open the folder for your game.
3. Copy **everything inside that game folder** beside the executable. Leave the outer `Install` folder outside the game. If you own both games, repeat with the other folder.

| Open in the ZIP | Files to copy | Put beside |
| --- | --- | --- |
| [Install/Vice City](Install/Vice%20City) | `ViceCityRagdoll.asi`, `ViceCityRagdoll.ini` | `gta-vc.exe` |
| [Install/GTA III](Install/GTA%20III) | `GTAIIIRagdoll.asi`, `GTAIIIRagdoll.ini` | `gta3.exe` |

For example, in Vice City the same folder should contain `gta-vc.exe`, your loader, `ViceCityRagdoll.asi` and `ViceCityRagdoll.ini`. Install only one copy of each plugin.

### 5. Check that it works

Load a free-roam save and check a normal NPC fall or a hit. Effects start automatically. To verify loading without hurting an NPC, open the log after playing and look for `v0.84 loaded`.

## Troubleshooting

- **Nothing happens.** Look for `ViceCityRagdoll.log` or `GTAIIIRagdoll.log` beside the ASI after launching. If the log is missing, check the loader, folder location, write access and logging settings. Enable file name extensions in Explorer to spot duplicate extensions.
- **Unsupported executable.** Check that the game is the original English PC 1.0 build.
- **Some characters still use the original animations.** Mission scripts can take priority. Test with an ordinary pedestrian in free roam.
- **The game closes on launch.** Move just this mod’s ASI outside the game folder, check for duplicate copies, and try the game with only the loader and one mod at a time.

**Updating or removing the mod** — Close the game. Keep backups outside its directory. Preserve your INI when updating. To uninstall, remove only the files you added for this mod and restore your backups. Leave shared dependencies in place for other mods.

[Plain text installation guide](START-HERE.txt)

## Keys

**J** runs a fatal shove test. **F9**, **F7** or **Shift + J** test dismemberment. These tests can kill a nearby NPC. **F10** clears saved poses and gore effects.

More: [install guide and history](Documentation/INSTALL.txt), [source and technical notes](Source/README.md).

## Works together with

- [GTA Gang Wars](https://github.com/shawramaland/GTA-Gang-Wars) adds turf battles, patrols and crews.
- [GTA Emotes](https://github.com/shawramaland/GTA-Emotes) adds a dance wheel and party mode.

Each mod also works alone.

## Credits

[Bullet](https://github.com/bulletphysics/bullet3) (zlib) and [MinHook](https://github.com/TsudaKageyu/minhook) by Tsuda Kageyu (BSD). All licences are in [LICENSES.txt](Documentation/LICENSES.txt).

## Licence

The mod is under the [MIT licence](LICENSE). The libraries keep their own licences, see [LICENSES.txt](Documentation/LICENSES.txt).

This is a fan mod and has nothing to do with Rockstar Games.
