/* ra_check: try the RetroAchievements part against the real retroachievements.org.
 *
 *   ra_check <user> <password> [rom file] [console]
 *
 * Signs in, and with a ROM, looks the game up and prints its achievements. Use your own
 * RetroAchievements account. The sign-in is remembered in the current folder
 * (retroachievements.json); run "ra_check --logout" to forget it. Nothing is unlocked: there is
 * no game running, so memory reads return nothing. */
#include "rl_achievements.h"
#include "rl_retroachievements.h"
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#  include <windows.h>
static void nap(void) { Sleep(50); }
#else
#  include <unistd.h>
static void nap(void) { usleep(50000); }
#endif

static uint32_t no_memory(uint32_t a, uint8_t* b, uint32_t n, void* ud) { (void)a; (void)b; (void)n; (void)ud; return 0; }

static void log_line(const char* line, void* ud) { (void)ud; printf("log: %s\n", line); }

static void show(const rl_ra_notice_t* n, void* ud) {
  (void)ud;
  printf("notice %d: %s%s%s\n", n->kind, n->title, n->text[0] ? " - " : "", n->text);
}

static void item(const rl_ra_achievement_t* a, void* ud) {
  (void)ud;
  printf("  [%s] %s (%u points)%s%s\n", a->group, a->title, a->points, a->unlocked ? " unlocked" : "", a->progress[0] ? " " : "");
}

static int wait_for(int (*done)(void), int seconds) {
  int i;
  for (i = 0; i < seconds * 20; i++) {
    rl_ra_idle();
    if (done()) return 1;
    nap();
  }
  return 0;
}
static int settled_login(void) { int s = rl_ra_status(); return s != RL_RA_SIGNING_IN; }
static int settled_game(void) { int s = rl_ra_status(); return s != RL_RA_LOADING && s != RL_RA_SIGNING_IN; }

int main(int argc, char** argv) {
  const char* console = argc > 4 ? argv[4] : "n64";
  rl_ach_init(console, no_memory, NULL);
  rl_ra_on_notice(show, NULL);
  rl_ra_on_log(log_line, NULL);
  rl_ra_set_data_dir(".");
  if (!rl_ra_enable("RecompAchievementsCheck", "1.1.0")) { printf("could not enable RetroAchievements\n"); return 1; }
  printf("User-Agent: %s\n", rl_ra_user_agent());
  if (argc > 1 && strcmp(argv[1], "--logout") == 0) { rl_ra_logout(); printf("signed out\n"); return 0; }
  wait_for(settled_login, 30);
  if (rl_ra_status() == RL_RA_SIGNED_OUT) {
    if (argc < 3) { printf("usage: ra_check <user> <password> [rom file] [console]\n"); return 1; }
    rl_ra_login(argv[1], argv[2]);
    wait_for(settled_login, 30);
  }
  if (rl_ra_status() == RL_RA_SIGNED_OUT) return 1;
  printf("signed in as %s\n", rl_ra_user());
  if (argc > 3) {
    rl_ra_load_game_file(argv[3]);
    wait_for(settled_game, 60);
    if (rl_ra_status() == RL_RA_ACTIVE) {
      printf("%s:\n", rl_ra_game_title());
      rl_ra_list(item, NULL);
    }
  }
  rl_ach_shutdown();
  return 0;
}
