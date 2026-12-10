/* RetroAchievements part, against a pretend server (no internet). Built either way:
 * without RL_ACH_RETROACHIEVEMENTS it checks that everything is a harmless no-op. */
#include "rl_achievements.h"
#include "rl_retroachievements.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;
#define CHECK(c, what) do { if (c) printf("ok   %s\n", what); else { printf("FAIL %s\n", what); fails++; } } while (0)

static uint8_t ram[0x800000]; /* N64 RDRAM, addresses as RetroAchievements uses them */
static uint32_t read_ram(uint32_t a, uint8_t* b, uint32_t n, void* ud) {
  (void)ud;
  if (a >= sizeof ram) return 0;
  if (a + n > sizeof ram) n = (uint32_t)(sizeof ram - a);
  memcpy(b, ram + a, n);
  return n;
}

static int recomp_unlocks; /* Recomp Achievements unlocks: RetroAchievements must never add to these */
static void recomp_unlock(uint32_t id, void* ud) { (void)id; (void)ud; recomp_unlocks++; }

/* ---- notices ---- */
static int seen[32];
static uint32_t last_unlock_id;
static char last_text[256];
static void on_notice(const rl_ra_notice_t* n, void* ud) {
  (void)ud;
  if (n->kind > 0 && n->kind < 32) seen[n->kind]++;
  if (n->kind == RL_RA_NOTICE_UNLOCK) last_unlock_id = n->id;
  snprintf(last_text, sizeof last_text, "%s", n->text);
}

/* ---- the pretend server ---- */
#define KNOWN_HASH "d55fd99697ec45fa9568b020a4488811" /* md5 of the test ROM below */
static char last_ua[256];
static char posts[64][512];
static int nposts;
static int offline;
static int awards;

static const char* SET =
  "{\"Success\":true,\"GameId\":1234,\"Title\":\"Test Game\",\"ConsoleId\":2,"
  "\"ImageIconUrl\":\"https://media.retroachievements.org/Images/000001.png\","
  "\"RichPresenceGameId\":1234,\"RichPresencePatch\":\"\",\"Sets\":[{"
  "\"AchievementSetId\":1111,\"GameId\":1234,\"Title\":null,\"Type\":\"core\","
  "\"ImageIconUrl\":\"https://media.retroachievements.org/Images/000001.png\","
  "\"Achievements\":["
  "{\"ID\":5501,\"Title\":\"First\",\"Description\":\"Reach 3\",\"Flags\":3,\"Points\":5,"
  "\"MemAddr\":\"0xH0001=3\",\"Author\":\"A\",\"BadgeName\":\"00234\",\"Created\":1367266583,\"Modified\":1376929305},"
  "{\"ID\":5502,\"Title\":\"Second\",\"Description\":\"Reach 7\",\"Flags\":3,\"Points\":10,"
  "\"MemAddr\":\"0xH0002=7\",\"Author\":\"A\",\"BadgeName\":\"00235\",\"Created\":1376970283,\"Modified\":1376970283}"
  "],\"Leaderboards\":[]}]}";

static int has(const char* post, const char* part) { return post && strstr(post, part) != NULL; }

static void fake_http(const char* url, const char* post, const char* ctype, const char* ua,
                      rl_ra_http_done_fn done, void* token, void* ud) {
  const char* body = "{\"Success\":true}";
  int status = 200;
  (void)url; (void)ctype; (void)ud;
  snprintf(last_ua, sizeof last_ua, "%s", ua ? ua : "");
  if (nposts < 64) snprintf(posts[nposts++], sizeof posts[0], "%s", post ? post : url);
  if (offline) { done(token, -1, NULL, 0); return; }
  if (has(post, "r=login2")) {
    if (has(post, "p=right") || has(post, "t=TOK123"))
      body = "{\"Success\":true,\"User\":\"Player\",\"AvatarUrl\":\"https://media.retroachievements.org/UserPic/Player.png\","
             "\"Token\":\"TOK123\",\"Score\":0,\"SoftcoreScore\":0,\"Messages\":0}";
    else {
      body = "{\"Success\":false,\"Error\":\"Invalid User/Password combination. Please try again\",\"Status\":401,\"Code\":\"invalid_credentials\"}";
      status = 401;
    }
  } else if (has(post, "r=achievementsets")) {
    body = has(post, "m=" KNOWN_HASH) ? SET : "{\"Success\":false,\"Error\":\"Unknown game\",\"Code\":\"not_found\",\"Status\":404}";
  } else if (has(post, "r=startsession")) {
    body = "{\"Success\":true,\"Unlocks\":[],\"HardcoreUnlocks\":[]}";
  } else if (has(post, "r=awardachievement")) {
    static char award[160];
    awards++;
    snprintf(award, sizeof award, "{\"Success\":true,\"Score\":0,\"SoftcoreScore\":5,\"AchievementID\":%d,\"AchievementsRemaining\":%d}",
             has(post, "a=5501") ? 5501 : 5502, awards >= 2 ? 0 : 1);
    body = award;
  }
  done(token, status, body, strlen(body)); /* answered at once: still delivered on the next frame */
}

static int posted(const char* a, const char* b) {
  int i;
  for (i = 0; i < nposts; i++) if (has(posts[i], a) && (!b || has(posts[i], b))) return 1;
  return 0;
}
static int posted_any(const char* a) { return posted(a, NULL); }
static void frames(int n) { while (n--) rl_ach_frame(); }

static int listed;
static void count(const rl_ra_achievement_t* a, void* ud) { (void)ud; if (a->title[0]) listed++; }

static uint8_t rom[4096];

int main(void) {
  int i;
  remove("retroachievements.json");
  for (i = 0; i < (int)sizeof rom; i++) rom[i] = (uint8_t)((i * 7) & 0xFF);
  rom[0] = 0x80; rom[1] = 0x37; rom[2] = 0x12; rom[3] = 0x40; /* N64 big-endian header */

  CHECK(rl_ra_enable("MyRecomp", "1.0.0") == 0, "refused before rl_ach_init");
  rl_ach_init("n64", read_ram, NULL);
  rl_ach_on_unlock(recomp_unlock, NULL);

  if (!rl_ra_available()) {
    CHECK(rl_ra_enable("MyRecomp", "1.0.0") == 0, "built without RetroAchievements: enable says no");
    rl_ra_login("a", "b"); rl_ra_load_game_hash(KNOWN_HASH); frames(5);
    CHECK(rl_ra_status() == RL_RA_OFF && rl_ra_list(NULL, NULL) == 0, "built without RetroAchievements: harmless");
    printf(fails ? "\n%d FAILED\n" : "\nall passed (RetroAchievements not built in)\n", fails);
    return fails ? 1 : 0;
  }

  rl_ra_set_http(fake_http, NULL);
  rl_ra_on_notice(on_notice, NULL);
  rl_ra_set_data_dir(".");

  CHECK(rl_ra_enable("My Recomp", "1.0.0") == 0, "a name with a space is refused");
  CHECK(rl_ra_enable("RecompLauncher", "1.0.0") == 0, "the launcher's name is refused");
  CHECK(rl_ra_enable("MyRecomp", "beta") == 0, "a version without a number is refused");
  CHECK(rl_ra_enable("MyRecomp", "1.3.0-beta2") == 1, "a proper name and version are accepted");
  CHECK(strncmp(rl_ra_user_agent(), "MyRecomp/1.3.0-beta2 (", 22) == 0, "User-Agent starts with the game's name and version");
  CHECK(strstr(rl_ra_user_agent(), ") rl_achievements/") && strstr(rl_ra_user_agent(), " rcheevos/"), "User-Agent names the library and rcheevos");
  printf("     User-Agent: %s\n", rl_ra_user_agent());
  CHECK(rl_ra_status() == RL_RA_SIGNED_OUT, "nobody signed in yet");

  /* the game is known before sign-in: it waits */
  rl_ra_load_game_data(rom, sizeof rom);
  frames(3);
  CHECK(!posted_any("r=achievementsets"), "no game lookup before sign-in");

  rl_ra_login("Player", "wrong");
  CHECK(seen[RL_RA_NOTICE_SIGN_IN_FAILED] == 0, "no notice outside rl_ach_frame");
  frames(1);
  CHECK(seen[RL_RA_NOTICE_SIGN_IN_FAILED] == 1 && rl_ra_status() == RL_RA_SIGNED_OUT, "wrong password: sign-in failed notice");

  rl_ra_login("Player", "right");
  frames(5);
  CHECK(seen[RL_RA_NOTICE_SIGNED_IN] == 1 && strcmp(rl_ra_user(), "Player") == 0, "signed in");
  {
    FILE* f = fopen("retroachievements.json", "rb");
    char buf[512] = {0};
    if (f) { size_t n = fread(buf, 1, sizeof buf - 1, f); buf[n] = 0; fclose(f); }
    CHECK(f && strstr(buf, "TOK123") && !strstr(buf, "right"), "token remembered, password not stored");
  }
  CHECK(posted("r=achievementsets", "m=" KNOWN_HASH), "game looked up by the ROM's fingerprint after sign-in");
  CHECK(posted("r=startsession", "h=0"), "session started in casual (h=0)");
  CHECK(seen[RL_RA_NOTICE_GAME_READY] == 1 && rl_ra_status() == RL_RA_ACTIVE, "game ready");
  CHECK(strcmp(rl_ra_game_title(), "Test Game") == 0, "game title");
  CHECK(strstr(last_ua, "MyRecomp/1.3.0-beta2") == last_ua, "requests carry the User-Agent");
  listed = 0;
  CHECK(rl_ra_list(count, NULL) == 2 && listed == 2, "achievement list has both");

  /* memory: rules wait for a change, then fire */
  ram[1] = 3;
  frames(3);
  CHECK(seen[RL_RA_NOTICE_UNLOCK] == 1 && last_unlock_id == 5501, "RetroAchievements unlock from memory");
  CHECK(posted("r=awardachievement", "h=0"), "unlock sent as casual (h=0)");
  CHECK(recomp_unlocks == 0, "never counted as a Recomp Achievements unlock");

  rl_ra_hold(1);
  ram[2] = 7;
  frames(5);
  CHECK(seen[RL_RA_NOTICE_UNLOCK] == 1, "held: rules not checked");
  rl_ra_hold(0);
  frames(3);
  CHECK(seen[RL_RA_NOTICE_UNLOCK] == 2 && seen[RL_RA_NOTICE_COMPLETED] == 1, "released: second unlock, set completed");

  /* save states */
  {
    size_t n = rl_ra_state_size();
    uint8_t* buf = n ? (uint8_t*)malloc(n) : NULL;
    CHECK(n > 0 && buf && rl_ra_state_save(buf, n) && rl_ra_state_load(buf, n), "state save and load");
    free(buf);
  }

  /* start again: signs in by itself with the remembered token */
  rl_ra_shutdown();
  memset(seen, 0, sizeof seen);
  nposts = 0;
  rl_ra_set_http(fake_http, NULL);
  rl_ra_set_data_dir(".");
  CHECK(rl_ra_enable("MyRecomp", "1.3.0") == 1, "enabled again");
  rl_ra_load_game_hash(KNOWN_HASH);
  frames(5);
  CHECK(posted("r=login2", "t=TOK123") && seen[RL_RA_NOTICE_SIGNED_IN] == 1, "signed in again with the token, no password");
  CHECK(rl_ra_status() == RL_RA_ACTIVE, "game active again from its fingerprint");

  /* unknown copy */
  rl_ra_load_game_hash("00000000000000000000000000000000");
  frames(5);
  CHECK(seen[RL_RA_NOTICE_GAME_NOT_FOUND] == 1 && rl_ra_status() == RL_RA_NO_GAME, "unknown copy: game not found, stays quiet");

  /* offline at start: keeps the token and doesn't sign out */
  rl_ra_shutdown();
  memset(seen, 0, sizeof seen);
  offline = 1;
  rl_ra_set_http(fake_http, NULL);
  rl_ra_set_data_dir(".");
  rl_ra_enable("MyRecomp", "1.3.0");
  frames(5);
  {
    FILE* f = fopen("retroachievements.json", "rb");
    CHECK(seen[RL_RA_NOTICE_SIGN_IN_FAILED] == 1 && seen[RL_RA_NOTICE_SIGN_IN_AGAIN] == 0 && f, "offline: sign-in waits, token kept");
    if (f) fclose(f);
  }
  offline = 0;

  rl_ra_logout();
  {
    FILE* f = fopen("retroachievements.json", "rb");
    CHECK(!f && rl_ra_status() == RL_RA_SIGNED_OUT, "sign out forgets the token");
    if (f) fclose(f);
  }

  rl_ach_shutdown();
  CHECK(rl_ra_status() == RL_RA_OFF, "rl_ach_shutdown stops RetroAchievements too");
  remove("retroachievements.json");
  printf(fails ? "\n%d FAILED\n" : "\nall passed\n", fails);
  return fails ? 1 : 0;
}
