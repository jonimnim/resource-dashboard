#ifndef SPECTRUM_H
#define SPECTRUM_H

#include "settings.h"
#include <SDL2/SDL.h>
#include <sys/types.h>

struct spectrum {
    pid_t pid;
    int fd;
    bool stopping, received, discard;
    Uint32 retry_at, stop_at, frame_at;
    char folder[64], config[128];
    char line[MAX_SPECTRUM_BARS * 5 + 1];
    size_t used;
    float bars[MAX_SPECTRUM_BARS];
    int count;
};

bool spectrum_init(struct spectrum *stream, const struct settings *settings);
bool spectrum_update(struct spectrum *stream, const struct settings *settings, bool wanted,
                     Uint32 now);
const char *spectrum_status(const struct spectrum *stream, Uint32 now);
void spectrum_close(struct spectrum *stream);

#endif
