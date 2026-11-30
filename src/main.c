#include "sdl_cava.h"
#include "sdl_dashboard.h"
#include "sdl_glsl.h"
#include "spectrum.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static volatile sig_atomic_t interrupted;

static void request_exit(int signal_number) {
    (void)signal_number;
    interrupted = 1;
}

static void shader_path(char path[PATH_MAX], const struct settings *s, const char *name) {
    if (name[0] == '/' || access(name, R_OK) == 0) {
        snprintf(path, PATH_MAX, "%s", name);
        return;
    }
    if (s->profile) {
        const char *slash = strrchr(s->profile, '/');
        if (slash) {
            int directory_length = (int)(slash - s->profile);
            int length =
                snprintf(path, PATH_MAX, "%.*s/shaders/%s", directory_length, s->profile, name);
            if (length > 0 && length < PATH_MAX && access(path, R_OK) == 0)
                return;
        }
    }
    char *base = SDL_GetBasePath();
    if (base) {
        int length =
            snprintf(path, PATH_MAX, "%s../share/resource-dashboard/shaders/%s", base, name);
        SDL_free(base);
        if (length > 0 && length < PATH_MAX && access(path, R_OK) == 0)
            return;
    }
    snprintf(path, PATH_MAX, "%s/%s", DASHBOARD_BUILD_SHADERS, name);
}

static bool init_window(struct settings *s) {
    if (s->gl) {
        char vertex[PATH_MAX], fragment[PATH_MAX];
        shader_path(vertex, s, s->vertex);
        shader_path(fragment, s, s->fragment);
        if (init_sdl_glsl_window(s->width, s->height, s->x, s->y, s->fullscreen, vertex, fragment))
            return true;
        fprintf(stderr, "OpenGL spectrum unavailable, using the SDL renderer.\n");
        cleanup_sdl_glsl();
        s->gl = false;
    }
    return init_sdl_window(s->width, s->height, s->x, s->y, s->fullscreen);
}

static void init_surface(struct settings *s, int *width, int *height) {
    char *colors[GRADIENT_COLORS];
    for (int i = 0; i < GRADIENT_COLORS; i++)
        colors[i] = s->gradient[i];
    if (s->gl) {
        init_sdl_glsl_surface(width, height, s->foreground, s->background, s->bar_width,
                              s->bar_spacing, s->gradient_count > 0, s->gradient_count, colors);
    } else {
        bool gradient = s->gradient_count && s->orientation == ORIENT_BOTTOM;
        init_sdl_surface(width, height, s->foreground, s->background, gradient, s->gradient_count,
                         colors);
    }
}

static int run_window(struct settings *s) {
    if (!init_window(s)) {
        fprintf(stderr, "Could not open the dashboard window: %s\n", SDL_GetError());
        cleanup_sdl();
        return EXIT_FAILURE;
    }

    struct spectrum stream;
    if (!spectrum_init(&stream, s))
        fprintf(stderr, "Could not prepare the configuration for the CAVA audio source.\n");
    float previous[MAX_SPECTRUM_BARS] = {0};
    int previous_pixels[MAX_SPECTRUM_BARS] = {0};
    int width, height;
    init_surface(s, &width, &height);

    while (!interrupted) {
        Uint32 now = SDL_GetTicks();
        bool wanted = dashboard_spectrum_rect().w > 0;
        bool changed = spectrum_update(&stream, s, wanted, now);
        dashboard_set_spectrum_status(wanted ? spectrum_status(&stream, now) : NULL);
        int rc;
        if (s->gl) {
            float bars[MAX_SPECTRUM_BARS];
            for (int i = 0; i < stream.count; i++)
                bars[i] = SDL_min(1.0f, stream.bars[i] * s->gain);
            rc = draw_sdl_glsl(stream.count, bars, previous, changed, s->continuous);
            memcpy(previous, bars, stream.count * sizeof(*bars));
        } else {
            bool horizontal = s->orientation == ORIENT_LEFT || s->orientation == ORIENT_RIGHT;
            int axis = horizontal ? height : width;
            int value_extent = horizontal ? width : height;
            int bar_width = SDL_max(1, SDL_min(s->bar_width, axis / stream.count));
            int spacing = SDL_min(s->bar_spacing, SDL_max(0, axis / stream.count - bar_width));
            int remainder = SDL_max(0, (axis - stream.count * (bar_width + spacing) + spacing) / 2);
            int pixels[MAX_SPECTRUM_BARS];
            for (int i = 0; i < stream.count; i++) {
                pixels[i] = (int)(stream.bars[i] * value_extent);
                if (!pixels[i] && s->idle_heads)
                    pixels[i] = 1;
            }
            rc = draw_sdl(stream.count, bar_width, spacing, remainder, value_extent, pixels,
                          previous_pixels, NULL, NULL, s->orientation,
                          s->gradient_count && s->orientation == ORIENT_BOTTOM);
            memcpy(previous_pixels, pixels, stream.count * sizeof(*pixels));
        }
        if (rc == -2)
            break;
        if (rc == -1)
            init_surface(s, &width, &height);
        Uint32 elapsed = SDL_GetTicks() - now;
        Uint32 frame_time = 1000 / s->fps;
        if (elapsed < frame_time)
            SDL_Delay(frame_time - elapsed);
    }
    spectrum_close(&stream);
    if (s->gl)
        cleanup_sdl_glsl();
    else
        cleanup_sdl();
    return EXIT_SUCCESS;
}

static void usage(FILE *file) {
    fprintf(file,
            "Usage: resource-dashboard [--config FILE] [--cava EXECUTABLE] [--renderer sdl|glsl]\n"
            "Right-click to configure panels. F11 or double-click toggles fullscreen. Q exits.\n");
}

int main(int argc, char **argv) {
    const char *profile = NULL, *binary = getenv("RESOURCE_DASHBOARD_CAVA"), *renderer = NULL;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) {
            usage(stdout);
            return EXIT_SUCCESS;
        }
        if (!strcmp(argv[i], "--version")) {
            puts("resource-dashboard " DASHBOARD_VERSION);
            return EXIT_SUCCESS;
        }

        const char *option = argv[i];
        if (i + 1 >= argc) {
            usage(stderr);
            return EXIT_FAILURE;
        }
        const char *value = argv[++i];
        if (!strcmp(option, "--config"))
            profile = value;
        else if (!strcmp(option, "--cava"))
            binary = value;
        else if (!strcmp(option, "--renderer") && (!strcmp(value, "sdl") || !strcmp(value, "glsl")))
            renderer = value;
        else {
            usage(stderr);
            return EXIT_FAILURE;
        }
    }
    if (profile && access(profile, R_OK) != 0) {
        perror(profile);
        return EXIT_FAILURE;
    }

    char *default_profile = profile ? NULL : settings_cava_profile();
    struct settings settings;
    settings_read(&settings, profile ? profile : default_profile);
    if (binary && *binary)
        settings.cava = binary;
    if (renderer)
        settings.gl = strcmp(renderer, "glsl") == 0;

    struct sigaction action = {.sa_handler = request_exit};
    sigemptyset(&action.sa_mask);
    sigaction(SIGINT, &action, NULL);
    sigaction(SIGTERM, &action, NULL);
    int rc = run_window(&settings);
    free(default_profile);
    return rc;
}
