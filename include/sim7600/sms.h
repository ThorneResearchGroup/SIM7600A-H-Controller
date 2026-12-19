#ifndef SIM7600_SMS_H
#define SIM7600_SMS_H

#include "sim7600/pdu.h"
#include "sim7600/types.h"

typedef struct {
    int used;
    char number[SIM_NUM_MAX];
    int ref;
    int total;
    char part[SIM_PARTS_MAX][SIM_BODY_MAX];
    int have[SIM_PARTS_MAX];
    int got;
    int indexes[SIM_PARTS_MAX];
    int nindex;
} sms_slot;

typedef struct {
    sms_slot slot[16];
} sms_assembly;

#define SMS_NEED 0
#define SMS_DONE 1
#define SMS_DROP 2

void sms_assembly_init(sms_assembly *box);
void sms_assembly_clear(sms_assembly *box);
int sms_assemble(sms_assembly *box, const pdu_message *msg, int modem_index, char *text, size_t text_n,
                 int *indexes, int *nindex);
int sms_restore_part(sms_assembly *box, const char *number, int ref, int total, int seq, const char *text);

int sms_parse_mr(const char *line);
int sms_parse_cmti(const char *line);
int sms_parse_cmgl_index(const char *line);

sim_status sms_refs_set(char *refs, size_t n, const int *mrs, int count);
sim_status sms_refs_apply(char *refs, size_t n, int mr, int ok, char *status, size_t status_n);

#endif
