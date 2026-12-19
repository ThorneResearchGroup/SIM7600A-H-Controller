#ifndef SIM7600_CLI_H
#define SIM7600_CLI_H

#include "sim7600/session.h"
#include "sim7600/types.h"

enum {
    CLI_GUI = 0,
    CLI_STATUS,
    CLI_SEND,
    CLI_PICTURE,
    CLI_MESSAGES,
    CLI_SYNC,
    CLI_DELETE_MESSAGES,
    CLI_CONTACTS,
    CLI_SAVE_CONTACT,
    CLI_SEEN,
    CLI_CALLS,
    CLI_DIAL,
    CLI_ANSWER,
    CLI_VOICEMAIL,
    CLI_HANGUP,
    CLI_DTMF,
    CLI_MUTE,
    CLI_SPEAKER,
    CLI_HOLD,
    CLI_JOIN,
    CLI_REJECT_WAITING,
    CLI_TRANSFER,
    CLI_DECLINE,
    CLI_PIN,
    CLI_PUK,
    CLI_IMPORT_PB,
    CLI_WRITE_PB,
    CLI_DELETE_PB,
    CLI_DATA_UP,
    CLI_DATA_DOWN,
    CLI_GPS_START,
    CLI_GPS_STOP,
    CLI_USSD,
    CLI_USSD_CANCEL,
    CLI_HTTP,
    CLI_HTTP_CONSOLE,
    CLI_FTP,
    CLI_MAIL_SEND,
    CLI_MAIL_LIST,
    CLI_MAIL_READ,
    CLI_MAIL_DELETE,
    CLI_SOCKET_OPEN,
    CLI_SOCKET_LISTEN,
    CLI_SOCKET_SEND,
    CLI_SOCKET_CLOSE,
    CLI_SOCKET_ESCAPE,
    CLI_AUDIO,
    CLI_VOLUME,
    CLI_FORWARD,
    CLI_CALLER_ID,
    CLI_CALL_WAITING,
    CLI_BARRING,
    CLI_SEARCH,
    CLI_AIRPLANE,
    CLI_NETWORK,
    CLI_OPERATOR,
    CLI_RETRY,
    CLI_HANDSET,
    CLI_IDENTITY,
    CLI_MANUAL
};

typedef struct {
    int help;
    int version;
    int verbose;
    int baud;
    char port[SIM_PATH_MAX];
    char error[160];
    int command;
    char text[SIM_BODY_MAX];
    char extra[256];
    char name[128];
    char path[SIM_PATH_MAX];
    int n1;
    int n2;
} cli_opts;

sim_status cli_parse(int argc, char **argv, unsigned uid, cli_opts *out);
sim_status cli_request(const cli_opts *opt, sim_request *req);
const char *cli_command_name(int command);
void cli_usage(char *dst, size_t n);
int chat_status_changed(const char *previous, const char *current);
int call_hold_chld(const char *waiting);
int cli_sms_row_matches(const char *direction, const char *row_peer, const char *row_body, const char *want_peer,
                        const char *want_body);

#endif
