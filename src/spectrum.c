#include "spectrum.h"

#include <errno.h>
#include <fcntl.h>
#include <ftw.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

static int remove_temp(const char *path, const struct stat *stat, int type, struct FTW *details) {
    (void)stat;
    (void)details;
    return type == FTW_DP ? rmdir(path) : unlink(path);
}

bool spectrum_init(struct spectrum *stream, const struct settings *settings) {
    *stream = (struct spectrum){.fd = -1, .count = settings->bars - settings->bars % 2};
    const char pattern[] = "/tmp/resource-dashboard.XXXXXX";
    memcpy(stream->folder, pattern, sizeof(pattern));
    if (!mkdtemp(stream->folder)) {
        stream->folder[0] = '\0';
        return false;
    }
    snprintf(stream->config, sizeof(stream->config), "%s/cava.conf", stream->folder);
    if (!settings_raw_config(settings, stream->config)) {
        spectrum_close(stream);
        return false;
    }
    return true;
}

static char **child_environment(char *config_home) {
    size_t count = 0;
    while (environ[count])
        count++;
    char **environment = malloc((count + 2) * sizeof(*environment));
    if (!environment)
        return NULL;
    size_t next = 0;
    for (size_t i = 0; i < count; i++) {
        if (strncmp(environ[i], "XDG_CONFIG_HOME=", sizeof("XDG_CONFIG_HOME=") - 1) != 0)
            environment[next++] = environ[i];
    }
    environment[next++] = config_home;
    environment[next] = NULL;
    return environment;
}

static bool start_spectrum(struct spectrum *stream, const char *binary) {
    int fds[2];
    if (pipe2(fds, O_CLOEXEC) != 0)
        return false;
    int flags = fcntl(fds[0], F_GETFL);
    if (flags < 0 || fcntl(fds[0], F_SETFL, flags | O_NONBLOCK) != 0) {
        close(fds[0]);
        close(fds[1]);
        return false;
    }
    posix_spawn_file_actions_t actions;
    int error = posix_spawn_file_actions_init(&actions);
    if (!error) {
        error = posix_spawn_file_actions_adddup2(&actions, fds[1], STDOUT_FILENO);
        if (!error)
            error =
                posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
        char config_home[sizeof(stream->folder) + sizeof("XDG_CONFIG_HOME=")];
        snprintf(config_home, sizeof(config_home), "XDG_CONFIG_HOME=%s", stream->folder);
        char **environment = child_environment(config_home);
        if (!error && environment) {
            char *const arguments[] = {(char *)binary, "-p", stream->config, NULL};
            pid_t pid;
            error = posix_spawnp(&pid, binary, &actions, NULL, arguments, environment);
            if (!error)
                stream->pid = pid;
        } else if (!error) {
            error = ENOMEM;
        }
        free(environment);
        posix_spawn_file_actions_destroy(&actions);
    }
    close(fds[1]);
    if (error) {
        close(fds[0]);
        return false;
    }
    stream->fd = fds[0];
    stream->used = 0;
    stream->discard = false;
    return true;
}

static bool read_frame(struct spectrum *stream, Uint32 now) {
    float parsed[MAX_SPECTRUM_BARS];
    int count = 0;
    unsigned value = 0;
    bool digits = false;
    for (size_t i = 0; i < stream->used; i++) {
        char ch = stream->line[i];
        if (ch >= '0' && ch <= '9') {
            value = value * 10 + (ch - '0');
            if (value > SPECTRUM_RANGE)
                return false;
            digits = true;
        } else if (ch == ';' && digits && count < MAX_SPECTRUM_BARS) {
            parsed[count++] = (float)value / SPECTRUM_RANGE;
            value = 0;
            digits = false;
        } else {
            return false;
        }
    }
    if (digits || count < 2)
        return false;
    stream->received = true;
    stream->frame_at = now;
    bool changed = count != stream->count || memcmp(parsed, stream->bars, count * sizeof(float));
    if (changed) {
        memcpy(stream->bars, parsed, count * sizeof(float));
        stream->count = count;
    }
    return changed;
}

static bool read_available(struct spectrum *stream, Uint32 now) {
    bool changed = false;
    // Drain queued frames while keeping the UI responsive if the writer floods the pipe.
    for (int chunk = 0; chunk < 16; chunk++) {
        char buffer[4096];
        ssize_t size = read(stream->fd, buffer, sizeof(buffer));
        if (size <= 0)
            break;
        for (ssize_t i = 0; i < size; i++) {
            if (buffer[i] == '\n') {
                if (!stream->discard)
                    changed |= read_frame(stream, now);
                stream->used = 0;
                stream->discard = false;
            } else if (!stream->discard) {
                if (stream->used < sizeof(stream->line))
                    stream->line[stream->used++] = buffer[i];
                else
                    stream->discard = true;
            }
        }
    }
    return changed;
}

static bool clear_spectrum(struct spectrum *stream) {
    bool changed = stream->received;
    stream->received = false;
    memset(stream->bars, 0, sizeof(stream->bars));
    return changed;
}

bool spectrum_update(struct spectrum *stream, const struct settings *settings, bool wanted,
                     Uint32 now) {
    bool changed = false;
    if (stream->pid) {
        if (waitpid(stream->pid, NULL, WNOHANG) == stream->pid) {
            close(stream->fd);
            stream->fd = -1;
            stream->pid = 0;
            stream->retry_at = stream->stopping ? now : now + 3000;
            stream->stopping = false;
            changed = clear_spectrum(stream);
        } else if (!wanted && !stream->stopping) {
            kill(stream->pid, SIGTERM);
            stream->stopping = true;
            stream->stop_at = now + 500;
            changed = clear_spectrum(stream);
        } else if (stream->stopping && SDL_TICKS_PASSED(now, stream->stop_at)) {
            kill(stream->pid, SIGKILL);
        }
    }
    if (!wanted || !stream->folder[0])
        return changed;
    if (!stream->pid && SDL_TICKS_PASSED(now, stream->retry_at)) {
        if (!start_spectrum(stream, settings->cava))
            stream->retry_at = now + 3000;
    }
    if (stream->fd >= 0 && !stream->stopping)
        changed |= read_available(stream, now);
    if (stream->received && SDL_TICKS_PASSED(now, stream->frame_at + 2000))
        changed |= clear_spectrum(stream);
    return changed;
}

const char *spectrum_status(const struct spectrum *stream, Uint32 now) {
    if (!stream->pid || !stream->folder[0])
        return "CAVA unavailable";
    if (!stream->received || SDL_TICKS_PASSED(now, stream->frame_at + 2000))
        return "Waiting for CAVA spectrum";
    return NULL;
}

void spectrum_close(struct spectrum *stream) {
    if (stream->pid) {
        kill(stream->pid, SIGTERM);
        for (int i = 0; i < 20; i++) {
            if (waitpid(stream->pid, NULL, WNOHANG) == stream->pid) {
                stream->pid = 0;
                break;
            }
            SDL_Delay(20);
        }
        if (stream->pid) {
            kill(stream->pid, SIGKILL);
            while (waitpid(stream->pid, NULL, 0) < 0 && errno == EINTR) {
            }
            stream->pid = 0;
        }
    }
    if (stream->fd >= 0) {
        close(stream->fd);
        stream->fd = -1;
    }
    if (stream->folder[0]) {
        nftw(stream->folder, remove_temp, 8, FTW_DEPTH | FTW_PHYS);
        stream->folder[0] = '\0';
    }
}
