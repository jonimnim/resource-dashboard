#include "settings.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static char *trim(char *value) {
    while (isspace((unsigned char)*value))
        value++;
    size_t length = strlen(value);
    while (length && isspace((unsigned char)value[length - 1]))
        value[--length] = '\0';
    return value;
}

static char *section_name(char *line) {
    if (*line != '[')
        return NULL;
    char *end = strchr(line + 1, ']');
    if (!end)
        return NULL;
    *end = '\0';
    return trim(line + 1);
}

static char *setting_value(char *text) {
    text = trim(text);
    if (*text == '\'' || *text == '"') {
        char *end = strchr(text + 1, *text);
        if (end) {
            *end = '\0';
            return text + 1;
        }
    }
    text[strcspn(text, ";#")] = '\0';
    return trim(text);
}

static int integer(const char *text, int minimum, int maximum, int fallback) {
    char *end;
    long value = strtol(text, &end, 10);
    return end != text && !*end && value >= minimum && value <= maximum ? (int)value : fallback;
}

static void color(char destination[8], const char *value) {
    if (strlen(value) == 7 && *value == '#' && strspn(value + 1, "0123456789ABCDEFabcdef") == 6)
        memcpy(destination, value, 8);
}

static void general(struct settings *s, const char *key, const char *value) {
    if (!strcasecmp(key, "framerate"))
        s->fps = integer(value, 1, 240, s->fps);
    else if (!strcasecmp(key, "bars"))
        s->bars = integer(value, 2, MAX_SPECTRUM_BARS, s->bars);
    else if (!strcasecmp(key, "bar_width"))
        s->bar_width = integer(value, 1, 1024, s->bar_width);
    else if (!strcasecmp(key, "bar_spacing"))
        s->bar_spacing = integer(value, 0, 1024, s->bar_spacing);
}

static void output(struct settings *s, const char *key, const char *value) {
    if (!strcasecmp(key, "method"))
        s->gl = strcasecmp(value, "sdl") != 0;
    else if (!strcasecmp(key, "sdl_width"))
        s->width = integer(value, 120, 16384, s->width);
    else if (!strcasecmp(key, "sdl_height"))
        s->height = integer(value, 80, 16384, s->height);
    else if (!strcasecmp(key, "sdl_x"))
        s->x = integer(value, -32768, 32767, s->x);
    else if (!strcasecmp(key, "sdl_y"))
        s->y = integer(value, -32768, 32767, s->y);
    else if (!strcasecmp(key, "sdl_full_screen"))
        s->fullscreen = integer(value, 0, 1, s->fullscreen);
    else if (!strcasecmp(key, "continuous_rendering"))
        s->continuous = integer(value, 0, 1, s->continuous);
    else if (!strcasecmp(key, "show_idle_bar_heads"))
        s->idle_heads = integer(value, 0, 1, s->idle_heads);
    else if (!strcasecmp(key, "sdl_glsl_gain"))
        s->gain = integer(value, 0, 10000, (int)(s->gain * 100)) / 100.0f;
    else if (!strcasecmp(key, "vertex_shader"))
        snprintf(s->vertex, sizeof(s->vertex), "%s", value);
    else if (!strcasecmp(key, "fragment_shader"))
        snprintf(s->fragment, sizeof(s->fragment), "%s", value);
    else if (!strcasecmp(key, "orientation")) {
        if (!strcasecmp(value, "left"))
            s->orientation = ORIENT_LEFT;
        else if (!strcasecmp(value, "right"))
            s->orientation = ORIENT_RIGHT;
        else if (!strcasecmp(value, "top"))
            s->orientation = ORIENT_TOP;
        else
            s->orientation = ORIENT_BOTTOM;
    }
}

void settings_read(struct settings *s, const char *profile) {
    *s = (struct settings){.width = 1024,
                           .height = 512,
                           .x = -1,
                           .y = -1,
                           .fps = 60,
                           .bars = 76,
                           .bar_width = 8,
                           .bar_spacing = 2,
                           .gl = true,
                           .idle_heads = true,
                           .gain = 1.0f,
                           .foreground = "#33cccc",
                           .background = "#111111",
                           .vertex = "pass_through.vert",
                           .fragment = "bar_spectrum.frag",
                           .profile = profile,
                           .cava = "cava"};
    FILE *file = profile ? fopen(profile, "r") : NULL;
    if (!file)
        return;
    char *line = NULL;
    size_t size = 0;
    enum { OTHER, GENERAL, OUTPUT, COLOR } section = OTHER;
    bool gradient = false;
    while (getline(&line, &size, file) >= 0) {
        char *key = trim(line);
        if (*key == '[') {
            char *name = section_name(key);
            section = !name                          ? OTHER
                      : !strcasecmp(name, "general") ? GENERAL
                      : !strcasecmp(name, "output")  ? OUTPUT
                      : !strcasecmp(name, "color")   ? COLOR
                                                     : OTHER;
            continue;
        }
        if (*key == ';' || *key == '#')
            continue;
        char *equals = strchr(key, '=');
        if (!equals)
            continue;
        *equals = '\0';
        key = trim(key);
        const char *value = setting_value(equals + 1);
        if (section == GENERAL)
            general(s, key, value);
        else if (section == OUTPUT)
            output(s, key, value);
        else if (section == COLOR) {
            if (!strcasecmp(key, "foreground"))
                color(s->foreground, value);
            else if (!strcasecmp(key, "background"))
                color(s->background, value);
            else if (!strcasecmp(key, "gradient"))
                gradient = integer(value, 0, 1, 0);
            else if (!strncasecmp(key, "gradient_color_", 15)) {
                int index = integer(key + 15, 1, GRADIENT_COLORS, 0);
                if (index)
                    color(s->gradient[index - 1], value);
            }
        }
    }
    if (gradient) {
        while (s->gradient_count < GRADIENT_COLORS && s->gradient[s->gradient_count][0])
            s->gradient_count++;
        if (s->gradient_count < 2)
            s->gradient_count = 0;
    }
    free(line);
    fclose(file);
}

char *settings_cava_profile(void) {
    const char *config = getenv("XDG_CONFIG_HOME");
    const char *home = getenv("HOME");
    if ((!config || !*config) && (!home || !*home))
        return NULL;
    const char *base = config && *config ? config : home;
    const char *suffix = config && *config ? "/cava/config" : "/.config/cava/config";
    size_t length = strlen(base) + strlen(suffix) + 1;
    char *path = malloc(length);
    if (path)
        snprintf(path, length, "%s%s", base, suffix);
    return path;
}

// Only pass settings relevant to audio. The dashboard owns the output protocol.
bool settings_raw_config(const struct settings *settings, const char *destination) {
    FILE *out = fopen(destination, "w");
    if (!out)
        return false;
    FILE *in = settings->profile ? fopen(settings->profile, "r") : NULL;
    bool valid = true;
    if (in) {
        char *line = NULL;
        size_t size = 0;
        enum { SKIP, AUDIO, GENERAL, OUTPUT } section = SKIP;
        while (getline(&line, &size, in) >= 0) {
            char *key = trim(line);
            if (*key == '[') {
                char *name = section_name(key);
                section = SKIP;
                if (name && !strcasecmp(name, "general"))
                    section = GENERAL;
                else if (name && !strcasecmp(name, "output"))
                    section = OUTPUT;
                else if (name && (!strcasecmp(name, "input") || !strcasecmp(name, "smoothing") ||
                                  !strcasecmp(name, "eq")))
                    section = AUDIO;

                if (section != SKIP)
                    fprintf(out, "[%s]\n", name);
                continue;
            }
            if (*key == ';' || *key == '#' || section == SKIP)
                continue;
            char *equals = strchr(key, '=');
            if (!equals)
                continue;
            *equals = '\0';
            key = trim(key);
            const char *value = trim(equals + 1);
            if (section == OUTPUT && strcasecmp(key, "channels") &&
                strcasecmp(key, "mono_option") && strcasecmp(key, "reverse"))
                continue;
            if (section == GENERAL &&
                (!strcasecmp(key, "bars") || !strcasecmp(key, "sleep_timer") ||
                 !strcasecmp(key, "live-config") || !strcasecmp(key, "draw_and_quit") ||
                 !strcasecmp(key, "zero_test") || !strcasecmp(key, "non_zero_test")))
                continue;
            fprintf(out, "%s = %s\n", key, value);
        }
        valid = !ferror(in);
        free(line);
        fclose(in);
    }
    // Fixed protocol delimiters allow recovery if the child writes diagnostics to stdout.
    fprintf(out,
            "\n[general]\n"
            "bars = %d\n"
            "[output]\n"
            "method = raw\n"
            "raw_target = /dev/stdout\n"
            "data_format = ascii\n"
            "ascii_max_range = %d\n"
            "bar_delimiter = 59\n"
            "frame_delimiter = 10\n",
            settings->bars - settings->bars % 2, SPECTRUM_RANGE);
    return fclose(out) == 0 && valid;
}
