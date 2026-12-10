/* A decomp or source port: the game's own code fires events, the list maps them to achievements.
 * Try it without the launcher:  RL_ACH_TEST=examples/events-list.json ./sample_events_port */
#include "rl_achievements.h"
#include <stdio.h>

static void beat_final_boss(void) {
  rl_ach_event("beat_final_boss");               /* where the game knows the boss is down */
}

static void load_save(void) {
  rl_ach_save_loaded();                          /* unlocks right after a load count as Casual */
}

int main(void) {
  int frame;
  rl_ach_set_info("example-decomp", "0.5.0");    /* your catalog id and version */
  rl_ach_init("", NULL, NULL);                   /* no console memory: events only */
  load_save();
  for (frame = 0; frame < 600; frame++) {
    rl_ach_frame();                              /* once per frame: cheap, keeps the link alive */
    if (frame == 60) rl_ach_event("tutorial_done");
    if (frame == 300) rl_ach_presence("World 1, 3 items");
    if (frame == 500) beat_final_boss();
  }
  rl_ach_shutdown();
  printf("done\n");
  return 0;
}
