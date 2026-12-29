# GTA Gore and Ragdolls

Physical ragdolls and blood for GTA III and Vice City. Version 0.84.

> This mod shows graphic violence.

**[Download v0.84 for both games (ZIP)](https://github.com/shawramaland/GTA-Gore-Ragdolls/releases/download/v0.84/GTA-Gore-Ragdolls-v0.84.zip)** · [Clean setup](#recommended-setup-for-clean-installations) · [Install](#install) · [Controls](#keys) · [Troubleshooting](#troubleshooting)

![Vice City: gang members falling in a shootout](Pictures/vice-city.gif)

![GTA III: a rocket hits a van and the men next to it](Pictures/gta-iii.gif)

*Recorded in the games.*

- People stumble, catch themselves, hold on to walls, go down on their knees or fall, depending on where and how hard they are hit.
- Someone who is falling keeps shooting, and the bullets go where his gun really points.
- Bullet holes stay where the bullet hit. Blood runs down clothes, drips, and spreads on the ground.
- Works in free roam and in missions. Mission scripts keep control of their own people.

## Recommended Setup for Clean Installations

Use the **classic English Windows PC 1.0** release. Changing the menu language does not change the executable version. The Definitive Edition, mobile and console versions are unsupported.

Launch the unmodified game once, then close it. Right-click the game shortcut and choose **Open file location**. The game folder contains `gta-vc.exe` for Vice City or `gta3.exe` for GTA III. Back up your saves and any files you plan to replace.

### 1. Install one ASI loader (required)

If ASI mods already work, keep your loader. Otherwise, download [Ultimate ASI Loader for Win32 (x86)](https://github.com/ThirteenAG/Ultimate-ASI-Loader/releases/download/Win32-latest/dinput8-Win32.zip), even on 64-bit Windows. Extract `dinput8.dll` beside the game executable. If that file already exists, check the [loader guide](https://github.com/ThirteenAG/Ultimate-ASI-Loader) before replacing it.

One ASI loader per game runs Gang Wars, Gore and Ragdolls, and Emotes, separately or together. You can run all three without CLEO or Mod Loader.

### 2. Add SilentPatch (recommended)

This optional patch fixes bugs in the original games. Download both ZIPs in the row for your game.

| Game | Executable | SilentPatch downloads |
| --- | --- | --- |
| Vice City | `gta-vc.exe` | [SilentPatch VC](https://github.com/CookiePLMonster/SilentPatch/releases/latest/download/SilentPatchVC.zip) + [DDraw](https://github.com/CookiePLMonster/SilentPatch/releases/latest/download/SilentPatchDDraw.zip) |
| GTA III | `gta3.exe` | [SilentPatch III](https://github.com/CookiePLMonster/SilentPatch/releases/latest/download/SilentPatchIII.zip) + [DDraw](https://github.com/CookiePLMonster/SilentPatch/releases/latest/download/SilentPatchDDraw.zip) |

Extract both ZIPs into the game folder. If you already have a `ddraw.dll`, check which mod uses it before replacing it. Launch the game to check that it starts, then close it. See the [SilentPatch setup guide](https://silentsblog.com/setup-instructions/) for help.

### 3. Check the character models

- **Vice City** works with the original characters.
- **GTA III** — The original jointed models and compatible skinned models both work. You can skip character upgrades for ragdolls.

If you also install Emotes, dancing in GTA III requires skinned characters. For skinned GTA III characters, one option is [Skin and Bones 3.0](https://libertycity.net/files/gta-3/114469-skin-and-bones-v3.0-v2.0.html). Check whether your pack needs Mod Loader (step 4) before you install it. Follow the pack’s instructions for both [III_Anim.asi](https://github.com/aap/iii_anim) and the matching models. Test the pack before adding another mod.

### 4. Set up Mod Loader only if a model pack needs it

Skip this step if you’re using the original characters. For Mod Loader, use Ultimate ASI Loader from step 1. Download [Mod Loader (ZIP)](https://github.com/thelink2012/modloader/releases/latest/download/modloader.zip) and follow the [Vice City and GTA III instructions](https://github.com/thelink2012/modloader/blob/master/doc/readme/Readme.md#installing-mod-loader).

- Put `modloader.asi` in the game’s `scripts` folder. Create it if needed.
- Put the supplied `modloader` folder beside the game executable. Each replacement pack goes in its own subfolder there.

## Install

Check that your ASI loader is ready. See [clean setup](#recommended-setup-for-clean-installations) if you’re starting from scratch. Install and test one mod at a time.

1. [Download the mod ZIP](https://github.com/shawramaland/GTA-Gore-Ragdolls/releases/download/v0.84/GTA-Gore-Ragdolls-v0.84.zip) and choose **Extract All** in Windows.
2. Find `Install` inside the extracted files. Open the folder for your game.
3. Copy **everything inside that game folder** beside the executable. Leave the outer `Install` folder outside the game. If you own both games, repeat with the other folder.

| Open in the ZIP | Files to copy | Put beside |
| --- | --- | --- |
| [Install/Vice City](Install/Vice%20City) | `ViceCityRagdoll.asi`, `ViceCityRagdoll.ini` | `gta-vc.exe` |
| [Install/GTA III](Install/GTA%20III) | `GTAIIIRagdoll.asi`, `GTAIIIRagdoll.ini` | `gta3.exe` |

For example, in Vice City the same folder should contain `gta-vc.exe`, your loader, `ViceCityRagdoll.asi` and `ViceCityRagdoll.ini`. Install only one copy of each plugin.

### Check that it works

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
