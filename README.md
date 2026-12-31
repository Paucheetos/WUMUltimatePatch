**English** | [Русский](README.ru.md)

# WUM Ultimate Patch

An all-in-one patch for **Worms Ultimate Mayhem** that brings together the fixes and quality-of-life improvements needed to play comfortably on modern PCs.

Includes all fixes from [Anniversary Patch](https://github.com/heatray/WUMPatch) by **Heatray** and [WUMMouseFix](https://github.com/emiwum/WUMMouseFix) by **Emishka**, along with a set of new improvements and a redesigned launcher.

---

## Features

### Smoothness & Controls
- **Smooth Camera & Objects (50 Hz -> Display FPS)** - removes the 50 Hz stutter on the camera, worms, projectiles, animations, and HUD indicators on 120-240 Hz monitors. Fully compatible with multiplayer.
- **Zero-Latency Camera Prediction (0 ms)** - makes mouse camera rotation feel instant by removing the remaining tick delay (requires "Smooth Camera" and "Raw Input").
- **Hardware Menu Cursor** - native in-game cursor with zero input lag. Automatically hides during 3D gameplay, stays inside the weapon panel grid, and selects cells accurately at the tip of the arrow.
- **Raw Input for Camera** - reads mouse movement directly without extra filtering or jitter.

### Graphics, Display & Convenience
- **Precise FPS Limiter** with ready-made presets for common monitor refresh rates (including G-Sync/FreeSync) and built-in VSync toggle.
- **8192 Shadow Maps** - increases shadow map resolution beyond the vanilla 4096 cap.
- **Borderless Windowed Mode** - Win key and PrintScreen/Snipping Tool work properly, and the cursor moves freely to a second monitor or other windows.
- **DXGI Flip-Model (Optional)** - fixes Discord full-screen streaming and OBS capture (adds slight input latency and GPU overhead, so it is disabled by default - not recommended unless you need it).
- **Disable Menu Attract Mode** - stops the game from starting a demo match when left idle in the menu.

### Audio
- **Mute Audio in Background** - automatically mutes the game when minimized or unfocused (does not touch the Windows volume mixer).
- **Weapon Sound Fixes** - restores the missing weapon charge sound, removes the 9-second voice delay when switching weapons, fixes volume and distance falloff for the Sheep, Sentry Gun, and Parachute, and replaces the gong sound on Homing Missile targeting errors with a fitting error sound.

### Redesigned Launcher (`Launcher.exe`)
- Compact native UI with **Dark and Light themes** (follows Windows or can be picked manually) and **EN/RU** language switching.
- **In-game language selector** right inside the launcher.
- **Auto-save** for all settings in `local.cfg` and `WUM.Patch.ini` + a **"Cancel"** button to exit without keeping your changes.
- **`.asi` Plugin Manager** - enable or disable mods in `plugins` and `scripts` with checkboxes, and edit their `.ini` configs right inside the launcher (right-click or double-click).

---

## Installation

1. Download `WUM_UltimatePatch.zip` from [Releases](https://github.com/Paucheetos/WUMUltimatePatch/releases/latest).
2. Extract the archive into your game's root folder (for example, `...\Steam\steamapps\common\WormsXHD\`), overwriting existing files.
3. Run `Launcher.exe` (via Steam or directly from the game folder), adjust your settings, and click **"Play"**.

> **Note:** if you already have older `WUM.Patch.asi`, `WUM.Loader.asi`, or `mousefix.asi` files installed, you don't have to delete them - the patch automatically skips duplicates.

---

## Archive Contents

- `Launcher.exe` - redesigned launcher for game, patch, mouse, and plugin settings.
- `dinput8.dll` - core patch module, `Data2` mod loader, and `.asi` plugin loader.
- `CG\`, `Data\`, `Data2\` - fixed shaders, language files, and assets from Anniversary Patch.
- `README.txt`, `README_EN.txt` - patch overview and installation guide (RU / EN).

---

## Useful Files & Diagnostics

- `WUM.Patch.ini` and `local.cfg` - configuration files (managed through the launcher).
- `WUM.Patch.log` - patch runtime log (can be opened from the "Launcher" tab).
- `WUM.Crash.log` and `WUM.Crash.dmp` - generated automatically if the game crashes, to help track down the cause.

---

## Building from Source

Requires **Visual Studio (MSVC)** with the C++ x86 (Win32) toolset and **CMake 3.16+**.

```powershell
.\build.ps1      # build Launcher.exe and dinput8.dll (32-bit x86)
.\install.ps1    # install into the game folder (backs up original Launcher.exe as .orig)
.\package.ps1    # package the release archive WUM_UltimatePatch.zip
.\uninstall.ps1  # uninstall the patch and restore original files
```

---

## Credits

This patch wouldn't exist without the great work of other community modders. Huge thanks to:

- **Heatray** for [Anniversary Patch](https://github.com/heatray/WUMPatch) and the `Data2` loader - they formed the foundation of this patch and fixed a ton of old issues in the game.
- [**Emishka**](https://steamcommunity.com/id/-imbas/) for [WUMMouseFix](https://github.com/emiwum/WUMMouseFix) - for giving the game proper mouse controls to build upon.

You guys are the best :)

---

## License

This project is licensed under the **MIT License** - see the [LICENSE](LICENSE) file for details.
