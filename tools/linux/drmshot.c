/* drmshot: saves what each active CRTC of a DRM device scans out as a PPM, for checking from a
 * shell what the RG DS's panels show under BananaOS (its menu draws into linear dumb buffers;
 * a GPU buffer with a compressing modifier, e.g. a game's, is refused by name). Not part of
 * okarina-linux. Needs root (DRM_IOCTL_MODE_GETFB2 hands out the handle only to the master or
 * CAP_SYS_ADMIN). Build in the arm64 container of tools/linux/build.sh:
 *   podman run --rm --arch arm64 -v "$PWD:/w" -w /w localhost/okarina-linux-arm64:12 \
 *     gcc -O2 -Wall -I/usr/include/libdrm -o build/linux-arm64/drmshot tools/linux/drmshot.c -ldrm
 * Usage: drmshot OUT-PREFIX [CARD]  ->  OUT-PREFIX-<crtc id>.ppm, one line per CRTC on stdout.
 * Sources: docs/reference/ (the kernel's DRM KMS uAPI: GETFB2, MAP_DUMB). */
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <xf86drm.h>
#include <xf86drmMode.h>
#include <drm_fourcc.h>

int main(int argc, char** argv) {
  if (argc < 2) return 2;
  int fd = open(argc > 2 ? argv[2] : "/dev/dri/card0", O_RDWR | O_CLOEXEC);
  if (fd < 0) { perror("open"); return 1; }
  drmModeRes* res = drmModeGetResources(fd);
  if (!res) { perror("resources"); return 1; }
  for (int i = 0; i < res->count_crtcs; i++) {
    drmModeCrtc* c = drmModeGetCrtc(fd, res->crtcs[i]);
    if (!c || !c->buffer_id) { printf("crtc %u: off\n", res->crtcs[i]); continue; }
    drmModeFB2* fb = drmModeGetFB2(fd, c->buffer_id);
    if (!fb) { printf("crtc %u: no fb\n", c->crtc_id); continue; }
    if ((fb->pixel_format != DRM_FORMAT_XRGB8888 && fb->pixel_format != DRM_FORMAT_ARGB8888) ||
        ((fb->flags & DRM_MODE_FB_MODIFIERS) && fb->modifier != DRM_FORMAT_MOD_LINEAR) || !fb->handles[0]) {
      printf("crtc %u: fb %ux%u format %08x modifier %llx: not a linear XRGB buffer\n", c->crtc_id,
             fb->width, fb->height, fb->pixel_format, (unsigned long long)fb->modifier);
      continue;
    }
    struct drm_mode_map_dumb m;
    memset(&m, 0, sizeof m);
    m.handle = fb->handles[0];
    if (drmIoctl(fd, DRM_IOCTL_MODE_MAP_DUMB, &m) != 0) { printf("crtc %u: no map\n", c->crtc_id); continue; }
    size_t len = (size_t)fb->pitches[0] * fb->height + fb->offsets[0];
    uint8_t* p = mmap(NULL, len, PROT_READ, MAP_SHARED, fd, (off_t)m.offset);
    if (p == MAP_FAILED) { printf("crtc %u: mmap failed\n", c->crtc_id); continue; }
    char name[512];
    snprintf(name, sizeof name, "%s-%u.ppm", argv[1], c->crtc_id);
    FILE* o = fopen(name, "wb");
    if (!o) { perror(name); return 1; }
    fprintf(o, "P6\n%u %u\n255\n", fb->width, fb->height);
    for (uint32_t y = 0; y < fb->height; y++) {
      const uint8_t* row = p + fb->offsets[0] + (size_t)y * fb->pitches[0];
      for (uint32_t x = 0; x < fb->width; x++) {
        uint8_t rgb[3] = {row[4 * x + 2], row[4 * x + 1], row[4 * x]};
        fwrite(rgb, 1, 3, o);
      }
    }
    fclose(o);
    munmap(p, len);
    printf("crtc %u: %ux%u -> %s\n", c->crtc_id, fb->width, fb->height, name);
  }
  return 0;
}
