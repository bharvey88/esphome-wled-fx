/* A plain C program rendering wled_fx effects through wled_fx_render.h.
 *
 *     render_example --size WxH --out DIR [--effect NAME] [--team RRGGBB,RRGGBB]
 *                    [--rgb565] [--gamma G]
 *
 * Renders each effect's gallery preview (wled_fx_render_preview_spec) into
 * DIR/NNN.rgb, NNN its index, and prints "frames<TAB>file<TAB>W<TAB>H<TAB>count<TAB>name"
 * for each, which tools/sim/check_render_lib.py lines up against the simulator's
 * --anim output. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "wled_fx_render.h"

static int render_one(const char *name, int w, int h, const char *dir, size_t index, const uint32_t *team,
                      size_t team_count, wled_fx_render_format format, float gamma) {
  wled_fx_render_spec spec;
  wled_fx_render_preview_spec(&spec, name, (uint16_t) w, (uint16_t) h);
  spec.team_colors = team;
  spec.team_count = team_count;
  spec.format = format;
  spec.gamma = gamma;

  const size_t bytes = wled_fx_render_buffer_bytes(&spec);
  void *buf = malloc(bytes);
  if (buf == NULL) {
    fprintf(stderr, "%s: out of memory\n", name);
    return 1;
  }
  const int rc = wled_fx_render(&spec, buf, bytes);
  if (rc != WLED_FX_RENDER_OK) {
    fprintf(stderr, "%s: wled_fx_render returned %d\n", name, rc);
    free(buf);
    return 1;
  }
  char path[1024];
  snprintf(path, sizeof(path), "%s/%03u.rgb", dir, (unsigned) index);
  FILE *fp = fopen(path, "wb");
  if (fp == NULL || fwrite(buf, 1, bytes, fp) != bytes) {
    fprintf(stderr, "%s: could not write %s\n", name, path);
    if (fp != NULL)
      fclose(fp);
    free(buf);
    return 1;
  }
  fclose(fp);
  free(buf);
  printf("frames\t%s\t%d\t%d\t%d\t%s\n", path, w, h, spec.frames, name);
  return 0;
}

int main(int argc, char **argv) {
  int w = 64, h = 32;
  const char *dir = NULL;
  const char *only = NULL;
  uint32_t team[18];
  size_t team_count = 0;
  wled_fx_render_format format = WLED_FX_RENDER_RGB888;
  float gamma = 1.0f;

  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--size") == 0 && i + 1 < argc) {
      if (sscanf(argv[++i], "%dx%d", &w, &h) != 2 || w <= 0 || h <= 0 || w > 65535 || h > 65535) {
        fprintf(stderr, "--size wants WxH\n");
        return 2;
      }
    } else if (strcmp(argv[i], "--out") == 0 && i + 1 < argc) {
      dir = argv[++i];
    } else if (strcmp(argv[i], "--effect") == 0 && i + 1 < argc) {
      only = argv[++i];
    } else if (strcmp(argv[i], "--team") == 0 && i + 1 < argc) {
      const char *p = argv[++i];
      while (*p != '\0' && team_count < 18) {
        char *end;
        team[team_count++] = (uint32_t) strtoul(p, &end, 16) & 0xFFFFFFu;
        if (end == p)
          break;
        p = *end == ',' ? end + 1 : end;
      }
    } else if (strcmp(argv[i], "--rgb565") == 0) {
      format = WLED_FX_RENDER_RGB565;
    } else if (strcmp(argv[i], "--gamma") == 0 && i + 1 < argc) {
      gamma = (float) atof(argv[++i]);
    } else {
      fprintf(stderr, "unknown argument %s\n", argv[i]);
      return 2;
    }
  }
  if (dir == NULL) {
    fprintf(stderr, "usage: render_example --size WxH --out DIR [--effect NAME] [--team RRGGBB,RRGGBB] "
                    "[--rgb565] [--gamma G]\n");
    return 2;
  }

  int failures = 0;
  const size_t count = wled_fx_render_effect_count();
  for (size_t i = 0; i < count; i++) {
    const char *name = wled_fx_render_effect_name(i);
    if (only != NULL && strcmp(only, name) != 0)
      continue;
    failures += render_one(name, w, h, dir, i, team_count ? team : NULL, team_count, format, gamma);
  }
  fprintf(stderr, "%u effect(s) registered, %d failure(s)\n", (unsigned) count, failures);
  return failures == 0 ? 0 : 1;
}
