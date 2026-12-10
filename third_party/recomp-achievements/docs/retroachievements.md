# RetroAchievements

The same library can also give your recomp [RetroAchievements](https://retroachievements.org), in casual mode, next to Recomp Achievements. One memory reader and one call per frame feed both.

RetroAchievements lets recomps and decomps use a game's existing achievement set in casual (softcore) mode, without asking first. The rules for that are theirs; this part of the library follows them for you:

- **Casual only.** Hardcore is always off and there's no call to turn it on.
- **The game's existing set, as it is.** It loads the set RetroAchievements already has for the original game. Nothing is changed or added.
- **Your game's own User-Agent.** Every request names your game and its version, for example `MyRecomp/1.3.0 (Windows NT 10.0.22631) rl_achievements/1.1 rcheevos/12.5`. It refuses to start without a name and version, and won't take RecompLauncher's name.

The two systems stay separate. RetroAchievements runs inside your game and talks to retroachievements.org directly. Its unlocks never go to RecompLauncher, and they don't count for Recomp Achievements points, levels or leaderboards. The player's RetroAchievements account is never sent to RecompLauncher. It works with or without the launcher.

## What fits

RetroAchievements' rules read the original console's memory. They work when your recomp keeps that memory laid out like the console.

| Recomp | RetroAchievements |
| --- | --- |
| N64 (N64Recomp) | Yes. RDRAM is laid out as on the console, and the N64 bridge already reads it |
| SNES, Game Boy, GBA, PS1, PS2 and other console-memory recomps | Yes, where RetroAchievements has a set for the game |
| Decomps and source ports with their own data layout | Usually not: the rules can't find their values |
| Xbox 360 (ReXGlue) | No: RetroAchievements doesn't cover the Xbox 360 |

The console name you pass to `rl_ach_init` picks the RetroAchievements console (`n64`, `snes`, `nes`, `gb`, `gbc`, `gba`, `nds`, `gc`, `wii`, `psx`, `ps2`, `psp`, `dc`, `saturn`, `md`, `sms`, `gg`, `pce` and others). Your memory reader must use RetroAchievements' addresses for that console, which are the same ones Recomp Achievements lists use: for N64, RDRAM offsets from `0x000000`.

## Adding it

1. Build with it: `-DRL_ACH_RETROACHIEVEMENTS=ON` (CMake), or compile `sdk/src/*.c` with `RL_ACH_WITH_RA`, `RC_CLIENT_SUPPORTS_HASH`, `RC_HASH_NO_ENCRYPTED` and `RC_HASH_NO_ZIP` defined, plus the rcheevos `client`, `api` and `hash` sources. On Windows link `winhttp`. Without the switch, every `rl_ra_` call does nothing, so the same code builds either way.

2. Turn it on after `rl_ach_init`:

```c
#include <rl_retroachievements.h>

rl_ach_init("n64", read_rdram, NULL);           // as before
rl_ra_set_data_dir(settings_folder);            // remembers the sign-in (a token, never the password)
rl_ra_on_notice(show_notice, NULL);             // popups and messages, drawn your way
rl_ra_enable("MyRecomp", "1.3.0");              // your game's name and version
rl_ra_load_game_file(rom_path);                 // the player's original ROM or disc image
```

`rl_ach_frame()` once per frame already runs both. While the game is paused, call `rl_ra_idle()` about once a second.

3. Tell it which game this is, once you have the player's copy. The fingerprint RetroAchievements uses comes from the original file, before any patching or extracting:

- `rl_ra_load_game_file(path)`: the player's ROM or disc image on disk.
- `rl_ra_load_game_data(data, size)`: the same, already in memory.
- `rl_ra_load_game_hash(md5)`: when your recomp only accepts one exact copy and has already checked it, pass the fingerprint RetroAchievements lists for that copy.

If RetroAchievements doesn't know the copy, you get an `RL_RA_NOTICE_GAME_NOT_FOUND` notice and the RetroAchievements part stays quiet for the session.

4. Add a RetroAchievements section to your settings (see below).

5. Show its notices (see below).

6. Put the credit line in your README and credits:

> RetroAchievements support powered by RetroAchievements (retroachievements.org)

## The settings section

A few controls are enough:

- When signed out: user name and password boxes and a **Sign In** button that calls `rl_ra_login(user, password)`. Don't keep the password after the call.
- When signed in: "Signed in as" with `rl_ra_user()`, and a **Sign Out** button that calls `rl_ra_logout()`.
- A line saying achievements are casual.
- An **Achievements** button or tab: `rl_ra_list(fn, ud)` gives every achievement with its group ("Unlocked", "Locked", "Almost There"), title, description, points and badge picture address.
- The credit, `RL_RA_CREDIT`: "Powered by RetroAchievements (retroachievements.org)".

`rl_ra_status()` tells you which state to show: signed out, signing in, signed in, loading, active, or no set for this copy.

## Notices

`rl_ra_on_notice` gets every popup and message, on your game's thread, during `rl_ach_frame` or `rl_ra_idle`. Each has a `kind`, a ready-to-show `title` and `text`, `points`, and an `image_url` (the badge or the game icon; downloading it is up to you). Label them as RetroAchievements so players can tell them from Recomp Achievements popups, which RecompLauncher shows.

| Kind | When | Show |
| --- | --- | --- |
| `RL_RA_NOTICE_SIGNED_IN` | sign-in worked | briefly |
| `RL_RA_NOTICE_SIGN_IN_FAILED` | wrong password or no connection | next to the sign-in boxes |
| `RL_RA_NOTICE_SIGN_IN_AGAIN` | the remembered sign-in stopped working | ask the player to sign in again |
| `RL_RA_NOTICE_GAME_READY` | the set is running: "3 of 40 achievements unlocked (casual)" | at the start of play |
| `RL_RA_NOTICE_GAME_NOT_FOUND` | no set for this copy | once, quietly |
| `RL_RA_NOTICE_UNLOCK` | an achievement unlocked | a popup with the badge, title and points |
| `RL_RA_NOTICE_COMPLETED` | every achievement in the set unlocked | a bigger popup |
| `RL_RA_NOTICE_PROGRESS` / `_HIDE` | progress on a counted achievement ("12/30") | a small corner popup |
| `RL_RA_NOTICE_CHALLENGE_SHOW` / `_HIDE` | a challenge is under way | the small badge, until hidden |
| `RL_RA_NOTICE_SERVER_ERROR` | RetroAchievements refused something | a short message |
| `RL_RA_NOTICE_DISCONNECTED` / `RECONNECTED` | offline, then back | a short message: unlocks wait and are sent later |

Without a callback, notices go to stderr.

## Fair play and mods

Casual mode allows save states and cheats, but the rules expect the original game. While gameplay-changing mods or cheats are on, call `rl_ra_hold(1)`, and `rl_ra_hold(0)` when they're off. If your recomp has save states, store `rl_ra_state_save` with them and give it back with `rl_ra_state_load`, so half-done rules carry on correctly. Call `rl_ra_reset()` when the game is reset.

## Internet

Built in: WinHTTP on Windows (part of Windows), and the system's libcurl on Linux and macOS, loaded when first needed so there's nothing to link. Requests run on their own threads; answers are handed to your game thread. On Android, or if you'd rather use your own HTTP code, give it with `rl_ra_set_http`. Offline unlocks are kept and sent when the connection comes back.

MinGW builds link winpthread for rcheevos' clock; static builds need nothing extra.

## Testing

`test_ra` runs the whole flow against a pretend server: sign-in, token, game lookup by fingerprint, casual unlocks, hold, save states, an unknown copy, offline, sign out.

```
cmake -S sdk -B build -DRL_ACH_TESTS=ON -DRL_ACH_RETROACHIEVEMENTS=ON
cmake --build build
./build/test_ra
```

`ra_check` tries the real server with your own RetroAchievements account: `./build/ra_check <user> <password> <rom file> n64` signs in, looks the game up and lists its achievements. `ra_check --logout` forgets the sign-in.

All calls are in [sdk/include/rl_retroachievements.h](../sdk/include/rl_retroachievements.h).
