/* A console recomp (N64, SNES, PS1...): the list's rules read console memory once per frame.
 * Try it without the launcher:  RL_ACH_TEST=examples/memory-list.json ./sample_memory_recomp */
#include "rl_achievements.h"
#include <stdio.h>
#include <string.h>

static unsigned char wram[0x20000];              /* the recomp's copy of console RAM */

/* Reads console memory at the console's own addresses. 0 for one the console doesn't have. */
static uint32_t read_ram(uint32_t address, uint8_t* buf, uint32_t n, void* ud) {
  (void)ud;
  if (address >= sizeof wram || n > sizeof wram - address) return 0;
  memcpy(buf, wram + address, n);
  return n;
}

int main(void) {
  int frame;
  rl_ach_set_info("example-snes-recomp", "1.0.0");
  rl_ach_init("snes", read_ram, NULL);
  for (frame = 0; frame < 600; frame++) {
    if (frame == 120) wram[0x0100] = 2;          /* the game changes its RAM: level 1 cleared */
    rl_ach_frame();                              /* from the VI or vblank hook */
  }
  rl_ach_shutdown();
  printf("done\n");
  return 0;
}
