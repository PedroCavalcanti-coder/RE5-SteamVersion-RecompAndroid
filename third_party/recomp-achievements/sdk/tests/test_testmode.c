/* Test Mode: no launcher, RL_ACH_TEST names a list; every message is written out and event
 * names that aren't on the list are called out. */
#include "rl_achievements.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint8_t ram[0x100];
static uint32_t read_ram(uint32_t a, uint8_t* b, uint32_t n, void* ud) {
  (void)ud;
  if (a >= sizeof ram) return 0;
  if (a + n > sizeof ram) n = (uint32_t)(sizeof ram - a);
  memcpy(b, ram + a, n);
  return n;
}

static int fails;
static void has(const char* log, const char* want) {
  if (!strstr(log, want)) { printf("missing: %s\n", want); fails++; }
}

int main(void) {
  const char* list = "/tmp/rl_testmode_list.json";
  const char* logp = "/tmp/rl_testmode.log";
  char log[8192];
  size_t n;
  FILE* f = fopen(list, "w");
  int i;
  fputs("{\"format\":1,\"game\":\"t\",\"source\":\"memory\",\"console\":\"snes\",\"achievements\":["
        "{\"id\":1,\"title\":\"Boss Down\",\"event\":\"beat_boss\"},"
        "{\"id\":2,\"title\":\"Pants On\",\"trigger\":\"0xH0019=2\"},"
        "{\"id\":3,\"title\":\"Broken\",\"trigger\":\"nonsense\"}]}", f);
  fclose(f);
  unsetenv("RL_SESSION");
  setenv("RL_ACH_TEST", list, 1);
  setenv("RL_ACH_TEST_LOG", logp, 1);
  if (rl_ach_init("snes", read_ram, NULL) != 0) { printf("connected?\n"); return 1; }
  rl_ach_event("beat_boss");
  rl_ach_event("beat_bos");                   /* a typo */
  for (i = 0; i < 3; i++) rl_ach_frame();
  ram[0x19] = 2;
  for (i = 0; i < 3; i++) rl_ach_frame();
  rl_ach_save_loaded();
  rl_ach_lboard(4, 99);
  rl_ach_shutdown();
  f = fopen(logp, "rb");
  n = f ? fread(log, 1, sizeof log - 1, f) : 0;
  if (f) fclose(f);
  log[n] = 0;
  has(log, "Test Mode: no launcher");
  has(log, "List: 3 achievements, memory rules running: 1");
  has(log, "PROBLEM: achievement #3: rule didn't parse");
  has(log, "Unlocked #1 \"Boss Down\" from event \"beat_boss\"");
  has(log, "PROBLEM: event \"beat_bos\" isn't on your list");
  has(log, "Unlocked #2 \"Pants On\" from a memory rule");
  has(log, "Save loaded");
  has(log, "Leaderboard #4: 99");
  has(log, "game closed");
  if (rl_ach_connected()) { printf("connected in Test Mode\n"); fails++; }
  printf(fails ? "FAIL\n%s" : "all passed\n", fails ? log : "");
  return fails != 0;
}
