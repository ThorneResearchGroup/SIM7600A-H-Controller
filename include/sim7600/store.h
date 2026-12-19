#ifndef SIM7600_STORE_H
#define SIM7600_STORE_H

#include "sim7600/types.h"

#include <stdint.h>

typedef struct store store;

typedef struct {
    int64_t id;
    char peer[SIM_NUM_MAX];
    char direction[8];
    char body[SIM_BODY_MAX];
    char created[40];
    char status[16];
    int segments;
    char refs[64];
    char audio[SIM_PATH_MAX];
    char image[SIM_PATH_MAX];
} store_message;

typedef struct {
    char number[SIM_NUM_MAX];
    char name[SIM_NAME_MAX];
    int unread;
    char preview[160];
    char updated[40];
} store_contact;

typedef struct {
    int64_t id;
    char peer[SIM_NUM_MAX];
    char direction[8];
    char result[16];
    char started[40];
    char ended[40];
} store_call;

store *store_open(const char *path);
void store_close(store *db);
sim_status store_set_query_only(store *db, int on);
sim_status store_probe_sql(store *db, const char *sql);

sim_status store_add_message(store *db, const char *peer, const char *direction, const char *body,
                             const char *created, const char *status, int segments, const char *refs,
                             int64_t *id);
sim_status store_add_mms(store *db, const char *peer, const char *body, const char *image, const char *created,
                         int64_t *id);
sim_status store_add_outgoing_mms(store *db, const char *peer, const char *body, const char *image, const char *created,
                                  int64_t *id);
sim_status store_add_voicemail(store *db, const char *peer, const char *path, const char *created, int64_t *id);
sim_status store_update_message(store *db, int64_t id, const char *status, const char *refs);
sim_status store_delete_messages(store *db, const char *peer);
int store_messages(store *db, const char *peer, store_message *out, int max);
sim_status store_message_by_id(store *db, int64_t id, store_message *out);
int store_messages_tail(store *db, const char *peer, store_message *out, int max);
int store_search(store *db, const char *like, store_message *out, int max);

sim_status store_save_contact(store *db, const char *number, const char *name, const char *updated);
int store_contacts(store *db, store_contact *out, int max);
sim_status store_set_unread(store *db, const char *number, int unread);

typedef struct {
    char peer[SIM_NUM_MAX];
    int ref;
    int total;
    int seq;
    char body[SIM_BODY_MAX];
} store_sms_part_row;

sim_status store_sms_part(store *db, const char *peer, int ref, int total, int seq, const char *body);
int store_sms_load(store *db, store_sms_part_row *out, int max);
sim_status store_sms_clear(store *db, const char *peer, int ref);
sim_status store_sms_commit(store *db, const char *created);

sim_status store_add_call(store *db, const char *peer, const char *direction, const char *result,
                          const char *started, int64_t *id);
sim_status store_finish_call(store *db, int64_t id, const char *result, const char *ended);
int store_calls(store *db, store_call *out, int max);

#endif
