#include "controller/joystick.h"
#include "engine.h"
#include "game/game_state.h"
#include "game/netplay.h"
#include "game/utils/settings.h"
#include "game/utils/version.h"
#include "platform/msgbox.h"
#include "platform/time.h"
#include "resources/resource_files.h"
#include "resources/resource_paths.h"
#include "resources/sgmanager.h"
#include "utils/allocator.h"
#include "utils/c_array_util.h"
#include "utils/c_string_util.h"
#include "utils/log.h"
#include "utils/random.h"

#include <SDL.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#if defined(USE_ARGTABLE)
#include <argtable3.h>
#endif

#ifndef SHA1_HASH
static const char *git_sha1_hash = "";
#else
static const char *git_sha1_hash = SHA1_HASH;
#endif

int main(int argc, char *argv[]) {
    // Set up initial state for misc things
    char *ip = NULL;
    char *lobbyaddr = NULL;
    char *oldlobbyaddr = NULL;
    char *trace_file = NULL;
    int retval = 1;
    unsigned short connect_port = 0;
    unsigned short listen_port = 0;
    engine_init_flags init_flags;

    memset(&init_flags, 0, sizeof(init_flags));
    init_flags.speed = -1;

#if defined(USE_ARGTABLE)
    struct arg_lit *help = arg_lit0("h", "help", "print this help and exit");
    struct arg_lit *vers = arg_lit0("v", "version", "print version information and exit");
    struct arg_str *force_audio_backend =
        arg_str0(NULL, "force-audio-backend", "<force-audio-backend>", "Force an audio backend to use");
    struct arg_str *force_renderer = arg_str0(NULL, "force-renderer", "<force-renderer>", "Force a renderer to use");
    struct arg_file *play = arg_filen("P", "play", "<file>", 0, 999, "Play an existing recfile");
    struct arg_file *play_description = arg_filen(NULL, "play-description", "<description>", 0, 999,
                                                  "Descriptions for the played recfiles (for rectests)");
    struct arg_file *rec = arg_file0("R", "rec", "<file>", "Record a new recfile");
    struct arg_lit *rec_asserts = arg_lit0(NULL, "rec-asserts", "Assert all HAR state on every tick");
    struct arg_lit *warp = arg_lit0(NULL, "warp", "run the game at warp speed");
    struct arg_int *speed = arg_int0(NULL, "speed", "<speed>", "game speed to use: 1-10");
    struct arg_str *log_level = arg_str0(NULL, "log-level", "<level>", "Log level (TRACE, DEBUG, INFO, WARN, ERROR)");
    struct arg_str *trace_channels = arg_str0(NULL, "log-trace", "<channels>",
                                              "Comma-separated log channels to enable "
                                              "(ai,rec)");
#if defined(ENABLE_NETPLAY)
    struct arg_str *connect = arg_str0("c", "connect", "<host>", "connect to a remote game");
    struct arg_lit *listen = arg_lit0("l", "listen", "wait for remote connection");
    struct arg_lit *lobby = arg_lit0(NULL, "lobby", "connect to lobby server");
    struct arg_str *lobbyarg =
        arg_str0(NULL, "lobby-addr", "<lobby server>", "Use <lobby server> as the lobby address to connect to");
    struct arg_int *port = arg_int0("p", "port", "<port>", "port to connect or listen on");
    struct arg_str *trace = arg_str0("t", "trace", "<file>", "Trace netplay events to file");
#endif
    struct arg_end *end = arg_end(30);
    void *argtable[] = {help,
                        vers,
                        force_audio_backend,
                        force_renderer,
                        play,
                        play_description,
                        rec,
                        rec_asserts,
                        warp,
                        speed,
                        log_level,
                        trace_channels,
#if defined(ENABLE_NETPLAY)
                        connect,
                        listen,
                        lobby,
                        lobbyarg,
                        port,
                        trace,
#endif
                        end};
    const char *progname = "openomf";

    // Make sure everything got allocated
    if(arg_nullcheck(argtable) != 0) {
        fprintf(stderr, "Error: insufficient memory\n");
        err_msgbox("Error: insufficient memory");
        return 1;
    }

    // Parse arguments
    int nerrors = arg_parse(argc, argv, argtable);

    // Handle help & version
    if(help->count > 0) {
        fprintf(stderr, "Usage: %s", progname);
        arg_print_syntax(stderr, argtable, "\n");
        fprintf(stderr, "\nArguments:\n");
        arg_print_glossary(stderr, argtable, "%-25s %s\n");
        goto exit_0;
    }
    if(vers->count > 0) {
        printf("OpenOMF v%s\n", get_version_string());
        printf("Source available at https://github.com/omf2097/ under MIT License\n");
        printf("(C) 2097 Tuomas Virtanen, Andrew Thompson, Hunter and others\n");
        goto exit_0;
    }

    // Handle errors
    if(nerrors > 0) {
        arg_print_errors(stderr, end, progname);
        fprintf(stderr, "Try '%s --help' for more information.\n", progname);
        retval = 1;
        goto exit_0;
    }

#if defined(ENABLE_NETPLAY)
    if(connect->count > 0) {
        init_flags.net_mode = NET_MODE_CLIENT;
        connect_port = 2097;
        ip = omf_strdup(connect->sval[0]);
    } else if(listen->count > 0) {
        init_flags.net_mode = NET_MODE_SERVER;
        listen_port = 2097;
    } else if(lobby->count > 0) {
        init_flags.net_mode = NET_MODE_LOBBY;
    }
    if(lobbyarg->count > 0) {
        lobbyaddr = omf_strdup(lobbyarg->sval[0]);
    }
    if(port->count > 0) {
        connect_port = port->ival[0] & 0xFFFF;
        listen_port = port->ival[0] & 0xFFFF;
    }
    if(trace->count > 0) {
        trace_file = omf_strdup(trace->sval[0]);
    }
#endif
    if(play->count > 0) {
        if(play_description->count > 0 && play->count != play_description->count) {
            fprintf(stderr, "Mismatched number of --play and --play-description options provided!");
            goto exit_0;
        }
        init_flags.playback = play->count;
        init_flags.rec_files = omf_calloc(play->count, sizeof(path));
        for(int i = 0; i < play->count; i++) {
            path_from_c(&init_flags.rec_files[i], play->filename[i]);
        }

        if(play_description->count > 0) {
            init_flags.rec_file_descriptions = omf_calloc(play_description->count, sizeof(str));
            for(int i = 0; i < play->count; i++) {
                str_from_c(&init_flags.rec_file_descriptions[i], play_description->filename[i]);
            }
        }

    } else if(rec->count > 0) {
        init_flags.record = 1;
        init_flags.rec_files = omf_malloc(1 * sizeof(path));
        path_from_c(&init_flags.rec_files[0], rec->filename[0]);
    }
    if(rec_asserts->count > 0) {
        init_flags.rec_asserts = true;
    }

    if(warp->count > 0) {
        init_flags.warpspeed = 1;
    }

    if(speed->count > 0) {
        init_flags.speed = speed->ival[0];
    }

    if(force_renderer->count > 0) {
        strncpy_or_truncate(init_flags.force_renderer, force_renderer->sval[0], sizeof(init_flags.force_renderer));
        init_flags.exit_rec_on_assert_fail = strcmp(init_flags.force_renderer, "NULL") == 0;
    }
    if(force_audio_backend->count > 0) {
        strncpy_or_truncate(init_flags.force_audio_backend, force_audio_backend->sval[0],
                            sizeof(init_flags.force_audio_backend));
    }
#endif // defined(USE_ARGTABLE)

    // Init log
    log_init();
#if defined(USE_COLORS)
    log_set_colors(true);
#else
    log_set_colors(false);
#endif
#if defined(DEBUGMODE)
    log_add_stderr(LOG_DEBUG, true);
    log_set_level(LOG_DEBUG);
#else
    log_set_level(LOG_INFO); // In release mode, drop debugs.
#endif

#if defined(USE_ARGTABLE)
    if(log_level->count > 0) {
        if(!is_log_level(log_level->sval[0])) {
            fprintf(stderr, "Invalid loging level value %s\n", log_level->sval[0]);
            retval = 1;
            goto exit_0;
        }
        log_set_level(log_level_text_to_enum(log_level->sval[0], LOG_INFO));
    }
    if(trace_channels->count > 0) {
        log_set_channel_filter(log_channels_from_string(trace_channels->sval[0]));
    }
#endif // defined(USE_ARGTABLE)

    // Load file paths
    if(!resource_path_init()) {
        retval = 1;
        goto exit_0;
    }
    resource_path_create_dirs();

    // Initialize logfile writing now that we have the directories.
    const path log_filename = get_log_filename();
    log_add_file(path_c(&log_filename), LOG_INFO);

    // Simple header
    log_info("Starting OpenOMF v%s", get_version_string());
    if(strlen(git_sha1_hash) > 0) {
        log_info("Git SHA1 hash: %s", git_sha1_hash);
    }

    // Random seed
    rand_seed(time(NULL));

    // Init config
    const path settings_filename = get_config_filename();
    if(settings_init(path_c(&settings_filename))) {
        err_msgbox("Failed to initialize settings file");
        log_error("Failed to initialize settings file");
        retval = 1;
        goto exit_1;
    }
    settings_load();

    // Network game override stuff
    if(ip) {
        log_debug("Connect IP overridden to %s", ip);
        omf_free(settings_get()->net.net_connect_ip);
        settings_get()->net.net_connect_ip = ip;
        // Set ip to NULL here since it will be freed by the settings.
        ip = NULL;
    }
    if(lobbyaddr) {
        log_debug("Lobby address overridden to %s", lobbyaddr);
        oldlobbyaddr = settings_get()->net.net_lobby_address;
        settings_get()->net.net_lobby_address = lobbyaddr;
    }

    if(trace_file) {
        omf_free(settings_get()->net.trace_file);
        settings_get()->net.trace_file = trace_file;
        trace_file = NULL;
    }
    if(connect_port > 0 && connect_port < 0xFFFF) {
        log_debug("Connect Port overridden to %u", connect_port & 0xFFFF);
        settings_get()->net.net_connect_port = connect_port;
    }
    if(listen_port > 0 && listen_port < 0xFFFF) {
        log_debug("Listen Port overridden to %u", listen_port & 0xFFFF);
        settings_get()->net.net_listen_port_start = listen_port;
    }

    if(!time_init()) {
        retval = 1;
        goto exit_2;
    }

    if(!joystick_init()) {
        retval = 1;
        goto exit_3;
    }

    // Init network play
    if(!netplay_init()) {
        err_msgbox("Failed to initialize network play");
        retval = 1;
        goto exit_4;
    }

    // Initialize engine
    if(engine_init(&init_flags)) {
        err_msgbox("Failed to initialize game engine: %s", log_last_error());
        retval = 1;
        goto exit_5;
    }

    // Run
    engine_run(&init_flags);
    retval = 0;

    // Close everything
    engine_close();
exit_5:
    netplay_quit();
exit_4:
    joystick_close();
exit_3:
    time_close();
exit_2:
    if(oldlobbyaddr) {
        // we probably don't want to save this override
        settings_get()->net.net_lobby_address = oldlobbyaddr;
    }
    settings_save();
    settings_free();
exit_1:
    log_info("Exit.");
    log_close();
exit_0:
    omf_free(init_flags.rec_files);
    if(init_flags.rec_file_descriptions) {
        for(unsigned i = 0; i < init_flags.playback; i++) {
            str_free(&init_flags.rec_file_descriptions[i]);
        }
        omf_free(init_flags.rec_file_descriptions);
    }
    omf_free(ip);
    omf_free(lobbyaddr);
    omf_free(trace_file);
#if defined(USE_ARGTABLE)
    arg_freetable(argtable, N_ELEMENTS(argtable));
#endif
    return retval;
}
