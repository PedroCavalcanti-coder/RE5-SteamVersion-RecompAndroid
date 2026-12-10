# Adding Recomp Achievements

Add `sdk/` to your build (CMake: `add_subdirectory(rl-achievements/sdk)` and link `rl_achievements`, or just compile `sdk/src/rl_achievements.c`, the rcheevos sources and cJSON into your project). Then pick the section that fits your recomp.

Every call is safe outside RecompLauncher: with no launcher to talk to, they return straight away.

## Xbox 360 (ReXGlue)

The game already unlocks its own achievements through the system, and ReXGlue catches them. You only pass them on.

- If your ReXGlue build is from late June 2026 or newer, you may not need to do anything: RecompLauncher watches the unlock file ReXGlue writes (`achievements/<TITLE ID>.toml` in your user data folder) and picks up new unlocks by itself.
- For the best result (instant toasts, ReXGlue's own toast hidden while the launcher shows one, saves flagged as they load), use the bridge in [sdk/bridges/rexglue.cpp](../sdk/bridges/rexglue.cpp). It's about twenty lines in `KernelState`.

RecompLauncher reads the achievement names and gamerscore from the player's own copy, so you don't write a list.

## N64 (N64Recomp and N64ModernRuntime)

Memory achievements: rules on RDRAM, checked once per frame.

1. Copy [sdk/bridges/n64modernruntime.cpp](../sdk/bridges/n64modernruntime.cpp) into your project.
2. In your init callback (it receives `rdram`), set the pointer and call `rl_ach_init("n64", read_rdram, nullptr)`.
3. Call `rl_ach_frame()` from `vi_callback`.
4. Call `rl_ach_save_loaded()` where the game loads a save, if you have a hook there.

Addresses in N64 lists are RDRAM offsets (`0x000000` to `0x7FFFFF`), the same ones emulators and decomp symbol maps use. The bridge handles N64Recomp's byte order.

## SNES, GB, GBA, PS1 and other memory-based recomps

The same as N64: give `rl_ach_init` the console name and a function that reads console memory at the console's own addresses, and call `rl_ach_frame()` once per frame.

```c
static uint32_t read_ram(uint32_t address, uint8_t* buf, uint32_t n, void* ud) {
  if (address + n > sizeof(g_wram)) return 0;   // an address the console doesn't have
  memcpy(buf, g_wram + address, n);
  return n;
}

rl_ach_init("snes", read_ram, NULL);
```

## Decompilations and source ports

Events: you fire them from your own code, and the list maps each name to an achievement.

```c
rl_ach_init("", NULL, NULL);
...
if (boss_defeated) rl_ach_event("beat_final_boss");
```

Use short, stable names. Firing an event twice is fine; an achievement unlocks once.

Call `rl_ach_frame()` once per frame here too, if you can. It's cheap without a memory list, and it's how the library hears from the launcher and finds it again if the connection drops.

## Your game already has achievements

Many ports already track their own achievements, and some have RetroAchievements code too. Keep it: call the library from the same place your game decides an achievement is earned, with your own stable names.

```c
/* where your game unlocks one of its own achievements */
void my_achievement_unlocked(const char* id, int from_save) {
  if (from_save) rl_ach_event_earlier(id);   /* the save already had it */
  else rl_ach_event(id);                     /* earned just now */
}
```

- Use your own ids as event names (`powerup-map`, `boss-black-knight`), and the list maps them to achievements. Your titles and descriptions can stay the ones your project already uses.
- When a save loads, call `rl_ach_save_loaded()`, then report what the save already has with `rl_ach_event_earlier`, whenever your game finds it. Those are kept but never count as Ranked, even if your check runs long after the load.
- Earning one again live later is fine: it moves up to Ranked.
- RetroAchievements code can stay as it is. Our list is our own, in your words, not a copy of RetroAchievements' set.

## Android builds

The same calls work in an Android build. RecompLauncher opens the game with `RL_SESSION` in the intent's extras instead of the environment, and the library connects to the launcher on the phone itself.

- Your app needs the `android.permission.INTERNET` permission (the channel is a local connection on the phone; nothing leaves it).
- On SDL2 or SDL3 there's nothing else to do: the library reads the extra from SDL's activity.
- Without SDL, pass it on before `rl_ach_init`: read `getIntent().getStringExtra("RL_SESSION")` in your activity and hand it to `rl_ach_set_session()` through your own JNI call.

Achievements on Android need RecompLauncher for Android with achievements support.

## RetroAchievements

Console-memory recomps can add RetroAchievements (casual) from the same memory reader: build with `-DRL_ACH_RETROACHIEVEMENTS=ON` and add a few `rl_ra_` calls. See [retroachievements.md](retroachievements.md).

## Leaderboards and "now playing"

Lists can have their own leaderboards (fastest boss, most coins) and a rich presence line ("World 3-2, 47 stars") that shows on the player's profile.

- **Memory lists** do both by themselves: the list holds the rules (see [SPEC.md](SPEC.md)).
- **Ports** send them from their own code:

```c
rl_ach_lboard(1, frames_taken);          // leaderboard 1 from the list, in its format
rl_ach_presence("World 3-2, 47 stars");  // sent only when it changes
```

### Leaderboards step by step

1. **Add the board to the game's list.** In the [List Builder](https://recomplauncher.com/achievements/make), under Leaderboards: a title, a description, how the value is shown, and Lower Is Better if it's a time. Each board gets a number (Board 1, Board 2...). Leaderboards live in the game's achievement list on our site, not in `recomplauncher.json`, which is why the JSON schema doesn't mention them. A list goes live once the team has checked it.
2. **Send results from your code** with that number: `rl_ach_lboard(board, value)`. Call it whenever there's a new result. Sending the same or a worse value again is fine.
3. **Players see the boards** on the game's Recomp Achievements page on recomplauncher.com and in the launcher, under the game's top players. Each shows the top 10 Ranked players.

**What to send**, by the board's Shown As:

| Shown As | Send |
| --- | --- |
| Score or Number | the number itself (a score, a count of wins) |
| Time in Frames | frames, at 60 a second |
| Time in Milliseconds | milliseconds |
| Time in Seconds | seconds |
| Time in Minutes | seconds (shown as minutes:seconds) |

Values are whole numbers (32-bit). For a count that only grows, like "Most Wins", send the new total each time it goes up.

**What counts.** Each player keeps their best value per board: the highest, or the lowest for times and Lower Is Better boards. A result counts as Ranked when it comes during a session the launcher saw running and nothing made the session Casual; only Ranked results show on the boards. A Ranked result is never replaced by a Casual one. Results sent while a maker is testing a draft list don't count. A result made offline is kept by the launcher and sent once it's back online.

**Xbox 360 games** that only use the unlock file have no library linked, so nothing can send a result. Add the bridge in [sdk/bridges/rexglue.cpp](../sdk/bridges/rexglue.cpp) (it starts the library with `rl_ach_init("x360", ...)`), then call `rl_ach_lboard` from your code.

**Testing.** Run the game outside RecompLauncher with Test Mode on (see Testing below): every result is written as `Leaderboard #1: 42`, so you can check the numbers before players see them.

## Keeping it fair

These make an unlock count as Casual instead of Ranked. Call them where they apply:

- `rl_ach_save_loaded()` whenever a save is loaded.
- `rl_ach_casual("cheats")` when a cheat menu, debug menu or trainer is used. Any short word works: `"save_state"`, `"debug"`, `"speedhack"`.

## The list

Memory and events lists are JSON files in the format in [SPEC.md](SPEC.md). RecompLauncher hosts them, so you can fix a rule without shipping an update. Send us your recomp and we'll write or check the list with you. Examples are in [examples/](../examples).

## Testing

**Test Mode, no launcher needed.** Set `RL_ACH_TEST` to your list file and start your game the usual way:

```
RL_ACH_TEST=my-list.json ./your-recomp                 # Linux, Mac
set RL_ACH_TEST=my-list.json && your-recomp.exe        # Windows
```

Every unlock, event, leaderboard entry and save load is written to the console and to `rl_achievements_test.log` (or the file in `RL_ACH_TEST_LOG`), with the achievement's title. An event name that isn't on your list and a rule that doesn't work are marked PROBLEM, so a typo shows straight away. Use `RL_ACH_TEST=1` to see the messages without a list. Test Mode only runs when the game wasn't started by RecompLauncher, and it does nothing unless you set it.


Run the tests in `sdk/tests`. `fake_launcher.py` plays the launcher's side of the channel and prints every message your build sends:

```
python3 sdk/tests/fake_launcher.py ./your-recomp
python3 sdk/tests/fake_launcher.py ./your-recomp --tcp   # the Android launcher's channel
```

In RecompLauncher, testers can turn on the dev tools to see the live message log, a memory viewer and a rule tester for each session.
