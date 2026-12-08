#include "now_playing.h"

#include <gio/gio.h>
#include <string.h>

#define MPRIS_PREFIX "org.mpris.MediaPlayer2."
#define MPRIS_PATH "/org/mpris/MediaPlayer2"
#define MPRIS_PLAYER "org.mpris.MediaPlayer2.Player"
#define DBUS_PROPERTIES "org.freedesktop.DBus.Properties"

static GThread *worker;
static GCancellable *cancel;
static GAsyncQueue *commands;
static GMutex track_lock;
static struct now_playing current;

struct playback_request {
    char session[sizeof(current.session)];
    const char *method;
};

static GVariant *player_properties(GDBusConnection *bus, const char *name) {
    g_autoptr(GVariant) result = g_dbus_connection_call_sync(
        bus, name, MPRIS_PATH, DBUS_PROPERTIES, "GetAll",
        g_variant_new("(s)", MPRIS_PLAYER), G_VARIANT_TYPE("(a{sv})"),
        G_DBUS_CALL_FLAGS_NO_AUTO_START, 300, cancel, NULL);
    return result ? g_variant_get_child_value(result, 0) : NULL;
}

static void copy_text(char *target, size_t size, const char *value) {
    g_strlcpy(target, value, size);
    const char *end;
    if (!g_utf8_validate(target, -1, &end))
        target[end - target] = '\0';
    g_strstrip(target);
}

static bool supported(GVariant *properties, const char *key) {
    gboolean enabled = FALSE;
    return g_variant_lookup(properties, key, "b", &enabled) && enabled;
}

static void read_track(GDBusConnection *bus, const char *name, GVariant *properties,
                       struct now_playing *track) {
    g_strlcpy(track->session, name, sizeof(track->session));
    if (supported(properties, "CanControl")) {
        if (supported(properties, "CanGoPrevious"))
            track->controls |= 1u << PLAYBACK_PREVIOUS;
        if (supported(properties, track->paused ? "CanPlay" : "CanPause"))
            track->controls |= 1u << PLAYBACK_TOGGLE;
        if (supported(properties, "CanGoNext"))
            track->controls |= 1u << PLAYBACK_NEXT;
    }

    const char *identity = "";
    g_autoptr(GVariant) result = g_dbus_connection_call_sync(
        bus, name, MPRIS_PATH, DBUS_PROPERTIES, "Get",
        g_variant_new("(ss)", "org.mpris.MediaPlayer2", "Identity"), G_VARIANT_TYPE("(v)"),
        G_DBUS_CALL_FLAGS_NO_AUTO_START, 300, cancel, NULL);
    g_autoptr(GVariant) value = NULL;
    if (result) {
        g_variant_get(result, "(v)", &value);
        if (g_variant_is_of_type(value, G_VARIANT_TYPE_STRING))
            identity = g_variant_get_string(value, NULL);
    }
    copy_text(track->source, sizeof(track->source), identity);
    if (!track->source[0])
        copy_text(track->source, sizeof(track->source), name + sizeof(MPRIS_PREFIX) - 1);

    g_autoptr(GVariant) metadata =
        g_variant_lookup_value(properties, "Metadata", G_VARIANT_TYPE_VARDICT);
    if (!metadata)
        return;

    const char *title;
    if (g_variant_lookup(metadata, "xesam:title", "&s", &title))
        copy_text(track->title, sizeof(track->title), title);
    g_auto(GStrv) artists = NULL;
    if (g_variant_lookup(metadata, "xesam:artist", "^as", &artists)) {
        g_autofree char *joined = g_strjoinv(", ", artists);
        copy_text(track->artist, sizeof(track->artist), joined);
    }
}

static char *refresh(GDBusConnection *bus, const char *previous, struct now_playing *track) {
    g_autoptr(GVariant) result = g_dbus_connection_call_sync(
        bus, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "ListNames",
        NULL, G_VARIANT_TYPE("(as)"), G_DBUS_CALL_FLAGS_NONE, 300, cancel, NULL);
    if (!result)
        return NULL;

    g_auto(GStrv) names = NULL;
    g_variant_get(result, "(^as)", &names);
    const char *selected = NULL;
    int best_rank = 0;
    g_autoptr(GVariant) selected_properties = NULL;
    for (char **name = names; *name && !g_cancellable_is_cancelled(cancel); name++) {
        if (!g_str_has_prefix(*name, MPRIS_PREFIX))
            continue;
        g_autoptr(GVariant) properties = player_properties(bus, *name);
        const char *status;
        if (!properties || !g_variant_lookup(properties, "PlaybackStatus", "&s", &status))
            continue;
        int rank = strcmp(status, "Playing") == 0 ? 2 : strcmp(status, "Paused") == 0;
        if (rank == 0 || rank < best_rank)
            continue;
        if (rank == best_rank && g_strcmp0(*name, previous) != 0 &&
            (g_strcmp0(selected, previous) == 0 || strcmp(*name, selected) >= 0))
            continue;
        best_rank = rank;
        selected = *name;
        g_clear_pointer(&selected_properties, g_variant_unref);
        selected_properties = g_steal_pointer(&properties);
    }
    if (!selected)
        return NULL;
    track->paused = best_rank == 1;
    read_track(bus, selected, selected_properties, track);
    return g_strdup(selected);
}

static gpointer poll_players(gpointer unused) {
    (void)unused;
    g_autoptr(GDBusConnection) bus = NULL;
    g_autofree char *previous = NULL;
    while (!g_cancellable_is_cancelled(cancel)) {
        if (!bus || g_dbus_connection_is_closed(bus)) {
            g_clear_object(&bus);
            bus = g_bus_get_sync(G_BUS_TYPE_SESSION, cancel, NULL);
            if (bus)
                g_dbus_connection_set_exit_on_close(bus, FALSE);
        }
        struct now_playing track = {0};
        char *selected = bus ? refresh(bus, previous, &track) : NULL;
        g_free(previous);
        previous = selected;
        g_mutex_lock(&track_lock);
        current = track;
        g_mutex_unlock(&track_lock);
        g_autofree struct playback_request *request =
            g_async_queue_timeout_pop(commands, G_TIME_SPAN_SECOND);
        if (request && request->method && bus && !g_cancellable_is_cancelled(cancel)) {
            g_autoptr(GVariant) result = g_dbus_connection_call_sync(
                bus, request->session, MPRIS_PATH, MPRIS_PLAYER, request->method, NULL,
                G_VARIANT_TYPE_UNIT, G_DBUS_CALL_FLAGS_NO_AUTO_START, 300, cancel, NULL);
        }
    }
    return NULL;
}

void now_playing_start(void) {
    if (worker)
        return;
    cancel = g_cancellable_new();
    commands = g_async_queue_new_full(g_free);
    worker = g_thread_try_new("now-playing", poll_players, NULL, NULL);
    if (!worker)
        now_playing_stop();
}

bool now_playing_read(struct now_playing *track) {
    g_mutex_lock(&track_lock);
    bool changed = strcmp(track->session, current.session) || strcmp(track->source, current.source) ||
                   strcmp(track->title, current.title) || strcmp(track->artist, current.artist) ||
                   track->paused != current.paused || track->controls != current.controls;
    if (changed)
        *track = current;
    g_mutex_unlock(&track_lock);
    return changed;
}

void now_playing_control(const struct now_playing *track, enum playback_control control) {
    if ((unsigned)control >= PLAYBACK_CONTROL_COUNT || !worker || !track->session[0] ||
        !(track->controls & (1u << control)))
        return;
    const char *methods[] = {"Previous", track->paused ? "Play" : "Pause", "Next"};
    struct playback_request *request = g_new0(struct playback_request, 1);
    g_strlcpy(request->session, track->session, sizeof(request->session));
    request->method = methods[control];
    g_async_queue_push(commands, request);
}

void now_playing_stop(void) {
    if (worker) {
        g_cancellable_cancel(cancel);
        g_async_queue_push(commands, g_new0(struct playback_request, 1));
        g_thread_join(worker);
        worker = NULL;
    }
    g_clear_object(&cancel);
    g_clear_pointer(&commands, g_async_queue_unref);
    current = (struct now_playing){0};
}
