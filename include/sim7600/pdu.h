#ifndef SIM7600_PDU_H
#define SIM7600_PDU_H

#include "sim7600/types.h"

typedef struct {
    int alphabet;
    int parts;
    int units;
    int per_part;
    int used_in_last;
    int left_in_last;
    int too_long;
} sms_plan;

typedef struct {
    int kind;
    char number[SIM_NUM_MAX];
    char text[SIM_BODY_MAX];
    int alphabet;
    int cls;
    int has_concat;
    int ref;
    int total;
    int seq;
    int mr;
    int status_ok;
    int status_code;
    int status_pending;
    char service_time[40];
    int dest_port;
    int orig_port;
    int ud_raw_len;
    uint8_t ud_raw[400];
} pdu_message;

sim_status gsm7_from_utf8(const char *text, uint8_t *septets, size_t cap, size_t *count);
sim_status gsm7_to_utf8(const uint8_t *septets, size_t count, char *out, size_t out_n);
int gsm7_can(const char *text);
sim_status gsm7_pack(const uint8_t *septets, size_t count, uint8_t *out, size_t cap, size_t *out_n);
sim_status gsm7_unpack(const uint8_t *packed, size_t packed_n, size_t septets, uint8_t *out, size_t cap);

sim_status sms_compose(const char *utf8, sms_plan *out);
sim_status pdu_build_submits(const char *number, const char *utf8, int report, char hex[][400], int *count);
sim_status pdu_decode(const char *hex, pdu_message *out);

#endif
