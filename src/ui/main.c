#include "app.h"

#include "sim7600/cli.h"
#include "sim7600/log.h"
#include "sim7600/str.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void print_help(const char *argv0) {
    const char *name = (argv0 != NULL && argv0[0] != '\0') ? argv0 : "sim7600-messenger";
    printf("%s %s\n", name, SIM_APP_VERSION);
    printf("Usage: sim7600-messenger [--port PATH] [--baud RATE] [--help] [--version]\n\n");
    printf("SMS, calls, and modem tools for the Waveshare SIM7600A-H.\n");
    printf("This is not an emergency telephone.\n");
}

int main(int argc, char **argv) {
    cli_opts opt;
    app_config cfg;
    platform io;
    posix_state *state;
    store *db;
    session *sess;
    char *gtk_argv[2];
    const char *home;
    int rc;

    if (cli_parse(argc, argv, getuid(), &opt) != SIM_OK) {
        fprintf(stderr, "%s\n", opt.error[0] != '\0' ? opt.error : "invalid arguments");
        return 1;
    }
    if (opt.help) {
        print_help(argc > 0 ? argv[0] : NULL);
        return 0;
    }
    if (opt.version) {
        printf("%s\n", SIM_APP_VERSION);
        return 0;
    }

    home = getenv("HOME");
    if (home == NULL || home[0] == '\0') {
        fprintf(stderr, "HOME is not set\n");
        return 1;
    }
    config_init(&cfg);
    if (config_set_paths(&cfg, home, getenv("XDG_CONFIG_HOME"), getenv("XDG_DATA_HOME")) != SIM_OK) {
        fprintf(stderr, "Could not build the configuration paths\n");
        return 1;
    }
    state = posix_state_new();
    if (state == NULL) {
        fprintf(stderr, "Could not start the platform layer\n");
        return 1;
    }
    platform_posix_init(&io, state);
    log_bind(&io, cfg.log_path);
    fprintf(stderr, "log %s\n", cfg.log_path);
    if (io.mkdirs == NULL || io.mkdirs(io.ctx, cfg.config_dir, 0700) != 0 ||
        io.mkdirs(io.ctx, cfg.data_dir, 0700) != 0) {
        fprintf(stderr, "Could not create the data directory\n");
        posix_state_free(state);
        return 1;
    }
    if (config_load(&cfg, &io, cfg.config_path) != SIM_OK) {
        fprintf(stderr, "Could not read the configuration. Continuing with defaults.\n");
    }
    app_note_file_modem(cfg.port, cfg.baud);
    if (opt.port[0] != '\0') {
        if (strlen(opt.port) >= sizeof cfg.port) {
            fprintf(stderr, "invalid port\n");
            posix_state_free(state);
            return 1;
        }
        sim_copy(cfg.port, sizeof cfg.port, opt.port);
    }
    if (opt.baud > 0) {
        cfg.baud = opt.baud;
    }

    db = store_open(cfg.db_path);
    if (db == NULL) {
        fprintf(stderr, "Could not open the message database\n");
        posix_state_free(state);
        return 1;
    }
    sess = session_new(&io, &cfg, db);
    if (sess == NULL) {
        fprintf(stderr, "Could not start the modem session\n");
        store_close(db);
        posix_state_free(state);
        return 1;
    }

    gtk_argv[0] = (argc > 0 && argv != NULL && argv[0] != NULL) ? argv[0] : "sim7600-messenger";
    gtk_argv[1] = NULL;
    rc = app_run(1, gtk_argv, sess, &cfg, &io);
    session_free(sess);
    store_close(db);
    posix_state_free(state);
    return rc;
}
