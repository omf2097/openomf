#include "utils/log.h"

#include <assert.h>
#include <stdarg.h>
#include <string.h>

#include "platform/mutex.h"
#include "platform/time.h"
#include "utils/allocator.h"
#include "utils/compat.h"
#include "utils/iterator.h"
#include "utils/str.h"
#include "utils/vector.h"

#define MAX_TARGETS 3
#define LOG_LEVELS 5

static char last_error[256];

typedef struct log_target {
    FILE *fp;
    log_level level;
    bool colors;
    bool close;
    omf_mutex *lock;
} log_target;

typedef struct log_state {
    bool colors;
    log_level level;
    log_channel_filter channel_filter;
    log_target targets[MAX_TARGETS];
    int target_count;
    uint32_t tick;
    bool in_fight;
} log_state;

static const char *level_names[] = {
    "TRACE", "DEBUG", "INFO", "WARN", "ERROR",
};

static const char *level_colors[] = {
    "\x1b[90m", "\x1b[36m", "\x1b[32m", "\x1b[33m", "\x1b[31m",
};

static const char *channel_names[TRACE_COUNT] = {
    [TRACE_AI] = "ai",       [TRACE_REC] = "rec",     [TRACE_NETWORK] = "network", [TRACE_GAMEPLAY] = "gameplay",
    [TRACE_VIDEO] = "video", [TRACE_AUDIO] = "audio",
};

static log_state *state = NULL;

void log_init(void) {
    assert(state == NULL);
    state = omf_calloc(1, sizeof(log_state));
    state->level = LOG_DEBUG;
    state->colors = false;
    state->target_count = 0;
}

log_level log_level_text_to_enum(const char *level, log_level default_value) {
    for(int i = 0; i < LOG_LEVELS; i++) {
        if(strcmp(level_names[i], level) == 0) {
            return i;
        }
    }
    return default_value;
}

bool is_log_level(const char *level) {
    for(int i = 0; i < LOG_LEVELS; i++) {
        if(strcmp(level_names[i], level) == 0) {
            return true;
        }
    }
    return false;
}

static void close_targets(void) {
    assert(state != NULL);
    for(int i = 0; i < state->target_count; i++) {
        const log_target *target = &state->targets[i];
        if(target->close) {
            fclose(target->fp);
        }
        if(target->lock) {
            omf_mutex_destroy(target->lock);
        }
    }
    state->target_count = 0;
}

void log_close(void) {
    if(state != NULL) {
        close_targets();
        omf_free(state);
    }
}

void log_set_level(log_level level) {
    assert(state != NULL);
    state->level = level;
}

void log_set_colors(bool toggle) {
    assert(state != NULL);
    state->colors = toggle;
}

void log_set_channel_filter(log_channel_filter filter) {
    assert(state != NULL);
    state->channel_filter = filter;
}

log_channel_filter log_channels_from_string(const char *modules) {
    log_channel_filter result = {0};
    vector tokens;
    str_split_c(&tokens, modules, ',', true);

    iterator it;
    vector_iter_begin(&tokens, &it);
    str *token;
    foreach(it, token) {
        bool recognized = false;
        for(trace_channel i = TRACE_AI; i < TRACE_COUNT; i++) {
            if(str_equal_c(token, channel_names[i])) {
                result.enabled[i] = true;
                recognized = true;
            }
        }
        if(!recognized) {
            // Parsed before any log target is guaranteed to exist, so log_warn() could be lost.
            fprintf(stderr, "Unknown log channel '%s'\n", str_c(token));
        }
    }

    vector_free(&tokens);
    return result;
}

// Format the message channel, not the active filter.
// Example: " [ai]"; empty for TRACE_NONE.
static void format_channel_tag(trace_channel module, char *buf, size_t len) {
    buf[0] = '\0';
    if(module <= TRACE_NONE || module >= TRACE_COUNT) {
        return;
    }

    snprintf(buf, len, " [%s]", channel_names[module]);
}

static void log_add_fp(FILE *fp, bool close, log_level level, bool colors) {
    assert(state != NULL);
    assert(state->target_count < MAX_TARGETS - 1);
    log_target *target = &state->targets[state->target_count++];
    target->close = close;
    target->fp = fp;
    target->level = level;
    target->colors = colors;
    target->lock = omf_mutex_create();
}

void log_add_stderr(log_level level, bool colors) {
    log_add_fp(stderr, false, level, colors);
}

void log_add_file(const char *filename, log_level level) {
    FILE *fp = fopen(filename, "w");
    if(fp) {
        log_add_fp(fp, true, level, false);
    }
}

static void format_timestamp(char *buffer, size_t len) {
    time_t t = time(NULL);
    struct tm *tm = localtime(&t);
    strftime(buffer, len, "%H:%M:%S", tm);
    buffer[len - 1] = '\0';
}

static inline bool drop_log(trace_channel module, log_level level, log_level threshold) {
    if(module != TRACE_NONE && state->channel_filter.enabled[module]) {
        return false;
    }
    return level < state->level;
}

ATTR_FORMAT_PRINTF(3, 0)
ATTR_NONNULL(3) static void log_vmsg_channel(trace_channel module, log_level level, const char *fmt, va_list args) {
    assert(state != NULL);
    assert(module >= TRACE_NONE && module < TRACE_COUNT);
    char dt[16];
    char module_tag[64];
    char tick_tag[16] = "";
    const char *color = level_colors[level];
    const char *name = level_names[level];

    if(drop_log(module, level, state->level)) {
        return;
    }

    if(level <= LOG_DEBUG && state->in_fight) {
        snprintf(tick_tag, sizeof(tick_tag), "[%" PRIu32 "] ", state->tick);
    }

    format_timestamp(dt, 16);
    format_channel_tag(module, module_tag, sizeof(module_tag));
    for(int i = 0; i < state->target_count; i++) {
        const log_target *target = &state->targets[i];
        if(drop_log(module, level, target->level)) {
            continue;
        }
        if(omf_mutex_lock(target->lock) != 0) {
            continue;
        }
        if(state->colors && target->colors) {
            fprintf(target->fp, "%s %s%-5s\x1b[0m%s \x1b[0m %s", dt, color, name, module_tag, tick_tag);
        } else {
            fprintf(target->fp, "%s %-5s%s %s", dt, name, module_tag, tick_tag);
        }
        va_list args_copy;
        va_copy(args_copy, args);
        vfprintf(target->fp, fmt, args_copy);
        va_end(args_copy);
        if(level == LOG_ERROR) {
            va_copy(args_copy, args);
            vsnprintf(last_error, sizeof(last_error), fmt, args_copy);
            va_end(args_copy);
        }
        if(state->colors && target->colors) {
            fprintf(target->fp, "\x1b[0m\n");
        } else {
            fprintf(target->fp, "\n");
        }
        fflush(target->fp);
        omf_mutex_unlock(target->lock);
    }
}

void log_msg(log_level level, const char *fmt, ...) {
    assert(state != NULL);
    va_list args;
    va_start(args, fmt);
    log_vmsg_channel(TRACE_NONE, level, fmt, args);
    va_end(args);
}

void log_trace(trace_channel module, const char *fmt, ...) {
    assert(state != NULL);
    va_list args;
    va_start(args, fmt);
    log_vmsg_channel(module, LOG_TRACE, fmt, args);
    va_end(args);
}

const char *log_last_error(void) {
    return last_error;
}

void log_set_tick(bool in_fight, uint32_t tick) {
    assert(state != NULL);
    state->in_fight = in_fight;
    state->tick = tick;
}
