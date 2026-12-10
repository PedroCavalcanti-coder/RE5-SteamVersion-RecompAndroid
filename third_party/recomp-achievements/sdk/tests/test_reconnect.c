/* Run by fake_launcher_reconnect.py: the launcher drops the connection and is slow to read;
 * nothing the game sends may be lost and no call may stall the game. */
#include "rl_achievements.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static double now(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec + ts.tv_nsec / 1e9;
}

static void frames(int n) { int i; for (i = 0; i < n; i++) { rl_ach_frame(); usleep(2000); } }

int main(void) {
  char name[600];
  double t0, slowest = 0;
  int i;
  if (!rl_ach_init("", NULL, NULL)) { printf("not connected\n"); return 1; }
  frames(50);
  rl_ach_event("drop_me");                 /* the launcher closes the connection on this one */
  frames(50);
  printf("connected_after_drop=%d\n", rl_ach_connected());
  rl_ach_event("while_away");              /* kept until the launcher is back */
  for (i = 0; i < 2000 && !rl_ach_connected(); i++) frames(1);
  frames(50);
  printf("reconnected=%d\n", rl_ach_connected());
  /* The launcher stops reading for a while: about 1 MB of events must not stall the game. */
  rl_ach_event("go_slow");
  frames(10);
  memset(name, 'x', sizeof name - 8);
  name[sizeof name - 8] = 0;
  for (i = 0; i < 1500; i++) {
    double t = now();
    char n[620];
    snprintf(n, sizeof n, "%04d_%s", i, name);
    rl_ach_event(n);
    t = now() - t;
    if (t > slowest) slowest = t;
  }
  printf("slowest_ms=%.1f\n", slowest * 1000);
  t0 = now();
  while (now() - t0 < 5) frames(1);       /* the launcher reads again: everything goes out */
  rl_ach_event("last");
  rl_ach_shutdown();
  return 0;
}
