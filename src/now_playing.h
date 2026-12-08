#ifndef NOW_PLAYING_H
#define NOW_PLAYING_H

#include <stdbool.h>

enum playback_control {
    PLAYBACK_PREVIOUS,
    PLAYBACK_TOGGLE,
    PLAYBACK_NEXT,
    PLAYBACK_CONTROL_COUNT
};

struct now_playing {
    char session[256];
    char source[256];
    char title[1024];
    char artist[1024];
    bool paused;
    unsigned controls;
};

void now_playing_start(void);
bool now_playing_read(struct now_playing *track);
void now_playing_control(const struct now_playing *track, enum playback_control control);
void now_playing_stop(void);

#endif
