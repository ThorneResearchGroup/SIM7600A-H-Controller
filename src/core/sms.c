#include "sim7600/sms.h"

#include "sim7600/str.h"

#include <stdio.h>
#include <string.h>

void sms_assembly_init(sms_assembly *box) {
    if (box == NULL) {
        return;
    }
    memset(box, 0, sizeof(*box));
}

void sms_assembly_clear(sms_assembly *box) {
    sms_assembly_init(box);
}

static int slot_count(const sms_assembly *box) {
    return (int)(sizeof box->slot / sizeof box->slot[0]);
}

static int find_slot(sms_assembly *box, const char *number, int ref) {
    int i;
    int n = slot_count(box);
    for (i = 0; i < n; i++) {
        if (box->slot[i].used && box->slot[i].ref == ref && sim_eq(box->slot[i].number, number)) {
            return i;
        }
    }
    return -1;
}

static int free_slot(sms_assembly *box) {
    int i;
    int n = slot_count(box);
    for (i = 0; i < n; i++) {
        if (!box->slot[i].used) {
            return i;
        }
    }
    return -1;
}

int sms_assemble(sms_assembly *box, const pdu_message *msg, int modem_index, char *text, size_t text_n,
                 int *indexes, int *nindex) {
    int slot;
    int i;
    size_t used = 0;
    sms_slot *item;
    if (box == NULL || msg == NULL || text == NULL || text_n == 0 || indexes == NULL || nindex == NULL) {
        return SMS_DROP;
    }
    *nindex = 0;
    text[0] = '\0';
    if (!msg->has_concat) {
        sim_copy(text, text_n, msg->text);
        indexes[0] = modem_index;
        *nindex = 1;
        return SMS_DONE;
    }
    if (msg->total < 1 || msg->total > SIM_PARTS_MAX || msg->seq < 1 || msg->seq > msg->total) {
        return SMS_DROP;
    }
    slot = find_slot(box, msg->number, msg->ref);
    if (slot < 0) {
        slot = free_slot(box);
        if (slot < 0) {
            return SMS_DROP;
        }
        item = &box->slot[slot];
        memset(item, 0, sizeof(*item));
        item->used = 1;
        item->ref = msg->ref;
        item->total = msg->total;
        sim_copy(item->number, sizeof item->number, msg->number);
    }
    item = &box->slot[slot];
    if (item->total != msg->total) {
        memset(item, 0, sizeof(*item));
        return SMS_DROP;
    }
    if (!item->have[msg->seq - 1]) {
        sim_copy(item->part[msg->seq - 1], sizeof item->part[msg->seq - 1], msg->text);
        item->have[msg->seq - 1] = 1;
        item->got++;
        item->indexes[item->nindex++] = modem_index;
    }
    if (item->got < item->total) {
        return SMS_NEED;
    }
    for (i = 0; i < item->total; i++) {
        size_t len = strlen(item->part[i]);
        if (used + len + 1 > text_n) {
            memset(item, 0, sizeof(*item));
            return SMS_DROP;
        }
        memcpy(text + used, item->part[i], len);
        used += len;
    }
    text[used] = '\0';
    for (i = 0; i < item->nindex; i++) {
        indexes[i] = item->indexes[i];
    }
    *nindex = item->nindex;
    memset(item, 0, sizeof(*item));
    return SMS_DONE;
}

int sms_restore_part(sms_assembly *box, const char *number, int ref, int total, int seq, const char *text) {
    int slot;
    sms_slot *item;
    if (box == NULL || number == NULL || number[0] == '\0' || text == NULL) {
        return SMS_DROP;
    }
    if (total < 1 || total > SIM_PARTS_MAX || seq < 1 || seq > total) {
        return SMS_DROP;
    }
    slot = find_slot(box, number, ref);
    if (slot < 0) {
        slot = free_slot(box);
        if (slot < 0) {
            return SMS_DROP;
        }
        item = &box->slot[slot];
        memset(item, 0, sizeof(*item));
        item->used = 1;
        item->ref = ref;
        item->total = total;
        sim_copy(item->number, sizeof item->number, number);
    }
    item = &box->slot[slot];
    if (item->total != total) {
        memset(item, 0, sizeof(*item));
        return SMS_DROP;
    }
    if (!item->have[seq - 1]) {
        sim_copy(item->part[seq - 1], sizeof item->part[seq - 1], text);
        item->have[seq - 1] = 1;
        item->got++;
    }
    return SMS_NEED;
}

int sms_parse_mr(const char *line) {
    int mr = -1;
    if (line == NULL || sscanf(line, "+CMGS: %d", &mr) != 1) {
        return -1;
    }
    if (mr < 0 || mr > 255) {
        return -1;
    }
    return mr;
}

int sms_parse_cmti(const char *line) {
    int index = -1;
    const char *comma;
    if (line == NULL || strstr(line, "+CMTI:") != line) {
        return -1;
    }
    comma = strchr(line, ',');
    if (comma == NULL || sscanf(comma + 1, "%d", &index) != 1 || index < 0) {
        return -1;
    }
    return index;
}

int sms_parse_cmgl_index(const char *line) {
    int index = -1;
    if (line == NULL || sscanf(line, "+CMGL: %d", &index) != 1 || index < 0) {
        return -1;
    }
    return index;
}

sim_status sms_refs_set(char *refs, size_t n, const int *mrs, int count) {
    size_t used = 0;
    int i;
    if (refs == NULL || n == 0 || (mrs == NULL && count > 0) || count < 0) {
        return SIM_ERR;
    }
    refs[0] = '\0';
    for (i = 0; i < count; i++) {
        char piece[16];
        int wrote = snprintf(piece, sizeof piece, "%s%d", i == 0 ? "" : ",", mrs[i]);
        if (used + (size_t)wrote + 1 > n) {
            return SIM_TRUNCATED;
        }
        memcpy(refs + used, piece, (size_t)wrote + 1);
        used += (size_t)wrote;
    }
    return SIM_OK;
}

sim_status sms_refs_apply(char *refs, size_t n, int mr, int ok, char *status, size_t status_n) {
    char next[64];
    char token[16];
    char *cursor;
    int found = 0;
    size_t used = 0;
    if (refs == NULL || status == NULL || n == 0 || status_n < 10) {
        return SIM_ERR;
    }
    if (!ok) {
        refs[0] = '\0';
        sim_copy(status, status_n, "failed");
        return SIM_OK;
    }
    sim_fmt(token, sizeof token, "%d", mr);
    next[0] = '\0';
    cursor = refs;
    while (*cursor != '\0') {
        char *field = cursor;
        char *comma = strchr(cursor, ',');
        if (comma != NULL) {
            *comma = '\0';
        }
        if (sim_eq(field, token)) {
            found = 1;
        } else if (field[0] != '\0') {
            size_t len = strlen(field);
            if (used != 0) {
                if (used + 1 >= sizeof next) {
                    return SIM_TRUNCATED;
                }
                next[used++] = ',';
            }
            if (used + len >= sizeof next) {
                return SIM_TRUNCATED;
            }
            memcpy(next + used, field, len);
            used += len;
            next[used] = '\0';
        }
        if (comma == NULL) {
            break;
        }
        cursor = comma + 1;
    }
    sim_copy(refs, n, next);
    if (!found) {
        sim_copy(status, status_n, "sent");
        return SIM_OK;
    }
    if (next[0] == '\0') {
        sim_copy(status, status_n, "delivered");
        return SIM_OK;
    }
    sim_copy(status, status_n, "sent");
    return SIM_OK;
}
