#ifndef SIM7600_TYPES_H
#define SIM7600_TYPES_H

#include <stddef.h>
#include <stdint.h>

typedef enum {
    SIM_OK = 0,
    SIM_ERR = 1,
    SIM_TIMEOUT = 2,
    SIM_DENIED = 3,
    SIM_UNSUPPORTED = 4,
    SIM_TRUNCATED = 5,
    SIM_BUSY = 6,
    SIM_PIN = 7,
    SIM_PUK = 8,
    SIM_CONFIRM = 9
} sim_status;

#define SIM_NUM_MAX 24
#define SIM_NAME_MAX 80
#define SIM_BODY_MAX 1600
#define SIM_PATH_MAX 512
#define SIM_LINE_MAX 2048
#define SIM_CMDS 16
#define SIM_CMD_LEN 384
#define SIM_PARTS_MAX 10
#define SIM_HTTP_SHOW 1048576
#define SIM_STAGE_MAX 5242880
#define SIM_APP_VERSION "2.0.0"

typedef struct {
    char cmd[SIM_CMDS][SIM_CMD_LEN];
    int n;
    int prompt;
    char payload[SIM_BODY_MAX];
    int payload_len;
    char error[160];
} cmd_list;

#endif
