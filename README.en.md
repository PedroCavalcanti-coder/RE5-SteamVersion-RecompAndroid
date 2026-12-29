# Resident Evil 5: Gold Edition — Static Recompilation (`re5-recompiled`)

[Português (BR)](README.md) · **English**

<a href="https://recomplauncher.com"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a>

[![Platform](https://img.shields.io/badge/Platform-Android%20ARM64-blue.svg)](#how-to-install-android)
[![Graphics](https://img.shields.io/badge/Graphics-Direct3D%209%20%E2%86%92%20Vulkan%20(vk2%20%2F%20DXVK)-orange.svg)](#graphics)
[![Version](https://img.shields.io/badge/Version-0.3-green.svg)](https://github.com/PedroCavalcanti-coder/RE5-SteamVersion-RecompAndroid/releases)
[![License](https://img.shields.io/badge/License-MIT%20(tooling%20%26%20runtime)-lightgrey.svg)](#legal)

> ### ⚠️ Before you download
> **1. The game files alone are not enough.** You also need the **clean executable** from your own copy (`re5dx9.clean.exe`): the game is compiled
> for your phone from it. Without it you can't play, and this project does not provide it.
>
> **2. Every new app version needs the game compiled again.** The fixes live inside the compiled code. Many people used the old version's code in
> the new APK, and bugs that were already fixed kept happening. Since 0.3 the app refuses code from another version. Your saves and game files are not affected.

A **static recompilation** of *Resident Evil 5: Gold Edition* (Steam, `re5dx9.exe`, x86 PE32) into portable C,
running natively on **Android ARM64** with Vulkan — no Wine, no Box64, no dynamic emulation.

**How it works:** the port **uses the decompilation of the clean executable** (`re5dx9.clean.exe`, the Steam executable
without the protection layer) to make the APK work. **Your** copy's executable is decompiled from x86 to C (the
**decompiled game**), compiled for ARM64 and linked to this project's runtime (Win32, Direct3D 9 → Vulkan, audio, input).
The APK does not ship the decompiled game: you generate it, on the PC (RE5Builder) or on the phone itself.

Based on the [pcrecomp](https://github.com/sp00nznet/pcrecomp) tooling and the
[nfsu2-recompiled](https://github.com/codepdbh/nfsu2-recompiled) reference architecture.

## It runs on a phone

![RE5 benchmark results on Android (version 0.1)](docs/media/android_dimensity7030_benchmark.webp)

▶️ **Video (version 0.1):** [docs/media/android_dimensity7030_benchmark.mp4](docs/media/android_dimensity7030_benchmark.mp4)

The picture and video above are from **version 0.1** (Dimensity 7030, DXVK, 1280x720 "High": **25.2 fps** average in the
game's own benchmark). **0.2 reaches up to ~2x that frame rate on some phones** (the author's measurements; they vary with
device, driver and settings). On a Galaxy A54 (Mali-G68) the benchmark now shows **45 fps in area 1 and 32 fps in area 2**.
The renderer that gives the most fps is the native **Vulkan 1.1 backend (vk2)**.

See what changed in 0.3 in the [release notes](docs/RELEASE_NOTES_0.3.md) (Portuguese).

## What's new in 0.2

- **Native Vulkan 1.1 renderer (vk2)**: the fastest one, with **FSR 1.0** (AMD) to render at a lower resolution and upscale.
- **Much higher fps** than 0.1 on many devices, with **FPS limit**, **vertical sync** (FIFO / Mailbox / immediate) and **frames in flight** options.
- **LAN multiplayer** over Wi-Fi (Bluetooth is experimental and untested), with a per-device player ID.
- **Achievements** (70), with the date of each.
- **Mods** with on/off switches, **priority** (▲▼) and **backup** of the original files.
- **Saves**: optional external folder for sync and backup.
- **On-screen controls** with a layout editor, rumble, gamepad support.
- **Custom GPU drivers** (Adreno/Snapdragon only) and a performance HUD.
- **UI in 6 languages** (Portuguese, English, Spanish, Japanese, Russian, Chinese).
- **New install flow**: the APK **ships nothing from the game**. The **decompiled game** is generated from **your** clean
  executable: **on your PC** with **RE5Builder** (small zip, ~35 MB, copied to the phone) or **on the phone itself**.

## How to install (Android)

You need **your own legally purchased copy of *Resident Evil 5: Gold Edition* (Steam)**. This project distributes no game files.

**Requirements**

| | |
|---|---|
| Phone | Android 10+ (API 29), ARM64, Vulkan GPU, ~12 GB free (game 8.5 GB + mods + backup) |
| PC | Windows 10/11 x64, ~4 GB free, ~15–25 min (first time; the catalog is cached afterwards) |
| From the game | the **`nativePC_MT`** folder and **`re5dx9.clean.exe`**: the game executable **without the Steam copy-protection layer**, from your own copy (2023-02-13 build; SHA-256 `4534003f…a4036`). This project **neither provides nor explains** how to obtain it. Other versions are accepted with a warning, no guarantee. |

**Step by step**

1. From the [**Releases**](https://github.com/PedroCavalcanti-coder/RE5-SteamVersion-RecompAndroid/releases) page, version 0.3, download **`re5_port_0.3.apk`** and **`RE5Builder_0.3_windows-x64.zip`**.
2. **On the PC:** extract the RE5Builder zip (keep the folder intact) and run **`RE5Builder.exe`**.
   - In "1", pick `re5dx9.clean.exe` (or the folder that has it).
   - In "2", pick where to save `RE5-jogo-decompilado.zip`.
   - Click **Decompilar o jogo** (decompile the game) and wait (~15–25 min). It never modifies your files and deletes its temporaries at the end.
   - Windows may show an "unknown publisher" warning (the program is unsigned): *More info → Run anyway*.
3. **On the phone:** install `re5_port_0.3.apk` (allow unknown sources) and open the app.
4. Under **Instalar o jogo** (install the game), pick the `.zip` or `.rar` of the game folder (it must contain `nativePC_MT`). Wait for the extraction.
5. Copy `RE5-jogo-decompilado.zip` to the phone. In the **Jogo decompilado** (decompiled game) card, tap **Escolher o zip do jogo decompilado…** and pick it.
   The card shows **Pronto** (ready) when the code matches your executable.
6. Tap **JOGAR** (play).

> **Updated the app?** Compile the game again (on the phone or with the same version of RE5Builder). The app warns you and keeps PLAY locked while the code is from another version.

**RecompLauncher (optional, Windows only):** RE5Builder ships with a `recomplauncher.json`. In [RecompLauncher](https://recomplauncher.com),
install this project, pick your `re5dx9.clean.exe` and press Play: RE5Builder opens with it already chosen, and `RE5-jogo-decompilado.zip` lands in the
*Open the generated code folder* button's folder. This generates the code **for the Android app**; the native PC game is not part of the release yet. There is no Linux or Mac support.

**Tips**

- Samsung: add the app to **Game Launcher** and set Game Booster to *Performance*.
- The first 2–3 launches are slower (shader/texture caches).
- Low fps? **Settings → Graphics**: **vk2** renderer, lower internal resolution or **FSR**.
- Stuck at 60 fps? Try **Vertical sync (vk2) → Mailbox** (it can stall the frame on some devices).

## How to add mods

Data mods (files that replace data in `nativePC_MT`) work. Mods that patch the executable or inject code
(DLL, `.asi`, trainers) **do not**: the executable is recompiled code.

1. A mod is a **`.zip` or `.rar`** containing the **`nativePC_MT`** folder (it mirrors the game folder).
   An optional `mod.json` (`{"descricao": "...", "autores": "..."}`) is shown in the app.
2. In the app: **Settings → Mods → Add mod** and pick the file.
3. Turn the mod's **switch** on. The app copies its files into the game and keeps a **backup** of the originals; turning it off restores them.
4. Two mods with the same file: the one **higher in the list** wins. Use **▲ and ▼** to change priority; ✕ removes a mod.
5. Space: each mod takes its own copy plus the backup of what it replaces (the two translation + dub mods use ~2.4 GB). Toggling the same mod on and off does **not** make the size grow.
6. You can also copy the mod folder straight to `Android/data/com.re5.recompiled/files/game/mods/<name>/nativePC_MT/`.

## LAN multiplayer

Devices must be on the **same Wi-Fi network**. One creates the room, the others search. Each install has its own **fixed player ID**
(the save is tied to it). Bluetooth is experimental and untested.

## Status and limitations

**Version 0.3 (alpha).** Playable from start to finish on several devices, with real limitations:

- Custom GPU driver: **Adreno only**. A Turnip driver on a **Mali** GPU does not work (the app refuses it).
- **Mali** GPUs can be stuck at 60 fps (vertical sync); on **Snapdragon + DXVK** characters may appear in T-pose with the stock driver.
- Returning from the background during gameplay can cause problems on some devices.
- The APK is signed with the **debug** key.
- **Native Windows** is not part of the 0.3 release: build from source (see [Building](#building)).

Details, numbers and evidence: [docs/STATUS.md](docs/STATUS.md) (in Portuguese).

## Graphics

- **vk2**: the project's native Vulkan 1.1 backend (Direct3D 9 → Vulkan), the fastest; supports FSR 1.0.
- **DXVK** (compatibility default): Direct3D 9 → Vulkan (native 1.9.2b port on Android).

On **Adreno**, import the driver ZIP under **Settings → Graphics → Custom Vulkan driver → Import .zip…**.
The **Mods** menu handles game files. If you used [Driver Driver](https://github.com/chosen-man/driver-driver/blob/main/docs/start/en.md) and chose Downloads,
open the creator’s folder under `Driver Driver`. Select the ZIP without extracting it and check the selected driver name.
The change takes effect the next time you start the game. To switch back, choose **System (default)**. Never use Turnip on Mali.

## Credits

- **Brazilian Portuguese translation and dub** — package *"Tradução e Dublagem do Resident Evil 5 Gold Edition"* by
  **Central de Traduções** (fan work, not distributed here): administration MJay and WannaNowProductions; translation and
  proofreading MJay; dub with AI-dubbed original voices; graphic editing MJay and TyAgO-ExTrEmE; testing MJay, TyAgO-ExTrEmE and
  WannaNowProductions; tools MJay, ElevenLabs and Rask; installer Brtraducoes (RevolutionJTG) and TyAgO-ExTrEmE.
- Open-source projects used: DXVK, SDL2, FAudio, FFmpeg, Dear ImGui, sse2neon, libadrenotools, capstone, pefile
  (full licenses in [THIRD_PARTY_NOTICES.txt](THIRD_PARTY_NOTICES.txt) and in the app: *Agradecimentos → Licenças*).
- *Resident Evil 5* is a work and trademark of Capcom.

## Building

Requirements: CMake 3.22+, Ninja, Python 3.11+, MinGW-w64/Clang (Windows) or Android NDK r27 and Gradle (Android).
The input executable (`re5dx9.clean.exe`) must be provided by whoever owns the game, in `bin_input/`.

```bash
pip install -r scripts/requirements.txt
python scripts/doctor.py                       # is the environment ready?
python scripts/recon.py --all                  # gate: is the input liftable?
python scripts/run_lift.py catalog && python scripts/run_lift.py lift
cmake --preset windows-x64 && cmake --build build/windows-x64
```

RE5Builder (PC) and the prebuilt SDK: `scripts/make_sdk.py` and `scripts/build_exe.py`; the core is `scripts/pc_builder.py`.

## Legal

This is a fan project, **not affiliated with Capcom**, and it **distributes no game files and no code derived from the game**.
The APK and RE5Builder contain nothing from the game: the decompiled game is generated by someone who owns a legitimate
copy, on the PC or the phone, from their own clean executable, and is never published. All original game content must come from a legally purchased copy of
*Resident Evil 5*. *Resident Evil* is a trademark of **Capcom Co., Ltd.** The code in this repository (tooling and
compatibility runtime) is under the MIT license.
