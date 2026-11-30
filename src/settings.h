#ifndef SETTINGS_H
#define SETTINGS_H

#include <limits.h>
#include <stdbool.h>

enum orientation { ORIENT_BOTTOM, ORIENT_TOP, ORIENT_LEFT, ORIENT_RIGHT };
enum { MAX_SPECTRUM_BARS = 512, SPECTRUM_RANGE = 1000, GRADIENT_COLORS = 8 };

struct settings {
    int width, height, x, y, fullscreen, fps, bars, bar_width, bar_spacing, gradient_count;
    bool gl, continuous, idle_heads;
    enum orientation orientation;
    float gain;
    char foreground[8], background[8], gradient[GRADIENT_COLORS][8];
    char vertex[PATH_MAX], fragment[PATH_MAX];
    const char *profile;
    const char *cava;
};

void settings_read(struct settings *settings, const char *profile);
char *settings_cava_profile(void);
bool settings_raw_config(const struct settings *settings, const char *destination);

#endif
