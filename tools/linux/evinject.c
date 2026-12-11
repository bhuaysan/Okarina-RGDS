/* evinject: writes input events into an evdev node of the RG DS under BananaOS, which the kernel
 * delivers to every reader as the device's own events (the device check of okarina-linux's input,
 * ROADMAP item 147 slice 3; `docs/reference/Linux input subsystem introduction - kernel.org.txt`).
 * Not part of okarina-linux. Build in the arm64 container of tools/linux/build.sh:
 *   podman run --rm --arch arm64 -v "$PWD:/w" -w /w localhost/okarina-linux-arm64:12 \
 *     gcc -O2 -Wall -o build/linux-arm64/evinject tools/linux/evinject.c
 * Usage: evinject DEV ITEM...; ITEM is TYPE CODE VALUE (decimal: 1 EV_KEY, 3 EV_ABS, 5 EV_SW),
 * "s" a SYN_REPORT, "w MS" a wait in milliseconds. Example, the joypad's A pressed and released:
 *   evinject /dev/input/event6 1 304 1 s w 100 1 304 0 s
 * bananad reads the same devices: a lid close suspends the device unless its bananad.conf says
 * lid_sleep = no. An axis value equal to the device's last one is not delivered (the kernel drops
 * unchanged values), and the joypad's own polling overwrites an injected stick at once. */
#include <fcntl.h>
#include <linux/input.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static int put(int fd, int t, int c, int v) {
  struct input_event e;
  memset(&e, 0, sizeof e);
  e.type = (unsigned short)t, e.code = (unsigned short)c, e.value = v;
  return write(fd, &e, sizeof e) == (ssize_t)sizeof e ? 0 : -1;
}

int main(int argc, char** argv) {
  if (argc < 3) return 2;
  int fd = open(argv[1], O_WRONLY);
  if (fd < 0) { perror(argv[1]); return 1; }
  for (int i = 2; i < argc;) {
    if (strcmp(argv[i], "w") == 0 && i + 1 < argc) {
      struct timespec t = {atoi(argv[i + 1]) / 1000, (atoi(argv[i + 1]) % 1000) * 1000000L};
      nanosleep(&t, NULL);
      i += 2;
    } else if (strcmp(argv[i], "s") == 0) {
      if (put(fd, EV_SYN, SYN_REPORT, 0)) { perror("write"); return 1; }
      i += 1;
    } else if (i + 2 < argc) {
      if (put(fd, atoi(argv[i]), atoi(argv[i + 1]), atoi(argv[i + 2]))) { perror("write"); return 1; }
      i += 3;
    } else {
      return 2;
    }
  }
  close(fd);
  return 0;
}
