#include "sim7600/at.h"

#include "sim7600/alloc.h"
#include "sim7600/str.h"

int session_at_hold(const at_engine *at);
void session_at_clear(const at_engine *at);

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#define AT_HOLD 512
#define AT_TX 1024
#define AT_READ 256
#define AT_TIMEOUT_MAX 180000
#define AT_PAYLOAD_MAX ((size_t)8 * 1024 * 1024)

struct at_engine {
    const platform *io;
    int fd;
    int pending;
    int transparent;
    int dead;
    int skipping;
    int payload_on;
    int64_t deadline;
    size_t payload_left;
    size_t tx_len;
    size_t tx_off;
    size_t hold_len;
    size_t line_len;
    char cmd[SIM_CMD_LEN];
    char line[SIM_LINE_MAX];
    char tx[AT_TX];
    char hold[AT_HOLD];
};

static int starts(const char *line, const char *prefix) {
    size_t n = strlen(prefix);
    return strncmp(line, prefix, n) == 0;
}

static int is_connect(const char *line) {
    if (!starts(line, "CONNECT")) {
        return 0;
    }
    return line[7] == '\0' || line[7] == ' ';
}

static int is_final(const char *line) {
    if (sim_eq(line, "OK")) {
        return 1;
    }
    if (sim_eq(line, "ERROR")) {
        return 1;
    }
    if (sim_eq(line, "BUSY")) {
        return 1;
    }
    if (sim_eq(line, "NO ANSWER")) {
        return 1;
    }
    if (sim_eq(line, "NO CARRIER")) {
        return 1;
    }
    if (sim_eq(line, "NO DIALTONE")) {
        return 1;
    }
    if (sim_eq(line, "COMMAND NOT SUPPORT")) {
        return 1;
    }
    if (is_connect(line)) {
        return 1;
    }
    if (starts(line, "+CME ERROR:")) {
        return 1;
    }
    if (starts(line, "+CMS ERROR:")) {
        return 1;
    }
    return 0;
}

static int is_urc(const char *line) {
    if (sim_eq(line, "RING")) {
        return 1;
    }
    if (starts(line, "+CRING:")) {
        return 1;
    }
    if (starts(line, "+CLIP:")) {
        return 1;
    }
    if (starts(line, "+CMTI:")) {
        return 1;
    }
    if (starts(line, "+CMT:")) {
        return 1;
    }
    if (starts(line, "+CDS:")) {
        return 1;
    }
    if (starts(line, "+CDSI:")) {
        return 1;
    }
    if (starts(line, "+CUSD:")) {
        return 1;
    }
    if (starts(line, "+RECEIVE,")) {
        return 1;
    }
    if (starts(line, "+CIPRXGET:")) {
        return 1;
    }
    if (starts(line, "+IPD")) {
        return 1;
    }
    if (starts(line, "+HTTPACTION:")) {
        return 1;
    }
    if (starts(line, "+FTPGET:")) {
        return 1;
    }
    if (starts(line, "+FTPPUT:")) {
        return 1;
    }
    return 0;
}

static int error_code(const char *line) {
    const char *p = strchr(line, ':');
    char *end = NULL;
    long value;
    if (p == NULL) {
        return -1;
    }
    p++;
    while (*p == ' ') {
        p++;
    }
    if (*p == '\0') {
        return -1;
    }
    errno = 0;
    value = strtol(p, &end, 10);
    if (errno != 0) {
        return -1;
    }
    if (end == p) {
        return -1;
    }
    if (*end != '\0') {
        return -1;
    }
    if (value < 0) {
        return -1;
    }
    if (value > 9999) {
        return -1;
    }
    return (int)value;
}

static int blank_line(const char *text) {
    size_t i = 0;
    while (text[i] == ' ') {
        i++;
    }
    return text[i] == '\0';
}

static void compact(at_engine *at, size_t used) {
    if (used == 0) {
        return;
    }
    memmove(at->hold, at->hold + used, at->hold_len - used);
    at->hold_len -= used;
}

static void classify(at_engine *at, const char *line, at_event *ev) {
    int final = is_final(line);
    ev->code = -1;
    if (at->pending && final) {
        at->pending = 0;
        if (sim_eq(line, "OK")) {
            ev->kind = AT_OK;
        } else {
            ev->kind = AT_ERROR;
            ev->code = error_code(line);
        }
    } else if (at->pending && !is_urc(line)) {
        ev->kind = AT_LINE;
    } else {
        ev->kind = AT_URC;
    }
    sim_copy(ev->text, sizeof ev->text, line);
}

static int finish_line(at_engine *at, at_event *ev) {
    at->line[at->line_len] = '\0';
    if (at->skipping) {
        at->skipping = 0;
        at->line_len = 0;
        ev->kind = AT_TRUNCATED;
        ev->code = -1;
        sim_copy(ev->text, sizeof ev->text, "line too long");
        return 1;
    }
    if (blank_line(at->line)) {
        at->line_len = 0;
        return 0;
    }
    if (at->pending && sim_eq(at->line, at->cmd)) {
        at->line_len = 0;
        return 0;
    }
    classify(at, at->line, ev);
    at->line_len = 0;
    return 1;
}

static int take_raw(at_engine *at, at_event *ev) {
    size_t n;
    if (at->hold_len == 0) {
        return 0;
    }
    n = at->hold_len;
    if (n > sizeof ev->raw) {
        n = sizeof ev->raw;
    }
    if (at->payload_on && n > at->payload_left) {
        n = at->payload_left;
    }
    memcpy(ev->raw, at->hold, n);
    ev->raw_len = n;
    compact(at, n);
    if (at->payload_on) {
        at->payload_left -= n;
        ev->code = (int)at->payload_left;
        if (at->payload_left == 0) {
            at->payload_on = 0;
            ev->kind = AT_PAYLOAD;
        } else {
            ev->kind = AT_DATA;
        }
    } else {
        ev->kind = AT_DATA;
        ev->code = -1;
    }
    return 1;
}

static int parse_hold(at_engine *at, at_event *ev, int force_cr) {
    size_t i = 0;
    if (at->transparent || at->payload_on) {
        return take_raw(at, ev);
    }
    while (i < at->hold_len) {
        char c = at->hold[i];
        int newline = 0;
        if (c == '\r') {
            if (i + 1 < at->hold_len) {
                if (at->hold[i + 1] == '\n') {
                    i += 2;
                } else {
                    i += 1;
                }
                newline = 1;
            } else if (force_cr) {
                i += 1;
                newline = 1;
            } else {
                break;
            }
        } else if (c == '\n') {
            i += 1;
            newline = 1;
        } else if (at->line_len == 0 && c == '>' && at->pending && !at->skipping) {
            i += 1;
            if (i < at->hold_len && at->hold[i] == ' ') {
                i += 1;
            }
            ev->kind = AT_PROMPT;
            ev->code = -1;
            ev->text[0] = '\0';
            compact(at, i);
            return 1;
        } else if (at->skipping) {
            i += 1;
        } else if (at->line_len >= SIM_LINE_MAX - 1) {
            at->skipping = 1;
            at->line_len = 0;
            i += 1;
        } else {
            at->line[at->line_len++] = c;
            i += 1;
        }
        if (newline) {
            if (finish_line(at, ev)) {
                compact(at, i);
                return 1;
            }
        }
    }
    compact(at, i);
    return 0;
}

static int flush_tx(at_engine *at, at_event *ev) {
    size_t left;
    int wrote;
    if (at->tx_off >= at->tx_len) {
        return 0;
    }
    left = at->tx_len - at->tx_off;
    wrote = at->io->serial_write(at->io->ctx, at->fd, at->tx + at->tx_off, left);
    if (wrote < 0 || (size_t)wrote > left) {
        at->dead = 1;
        at->pending = 0;
        at->tx_len = 0;
        at->tx_off = 0;
        ev->kind = AT_IO;
        ev->code = -1;
        sim_copy(ev->text, sizeof ev->text, "write failed");
        return 1;
    }
    at->tx_off += (size_t)wrote;
    if (at->tx_off >= at->tx_len) {
        at->tx_len = 0;
        at->tx_off = 0;
    }
    return 0;
}

static sim_status start_tx(at_engine *at, const void *data, size_t n) {
    int wrote;
    if (at->fd < 0 || at->io->serial_write == NULL) {
        return SIM_ERR;
    }
    if (n == 0) {
        return SIM_OK;
    }
    if (n > sizeof at->tx) {
        return SIM_TRUNCATED;
    }
    wrote = at->io->serial_write(at->io->ctx, at->fd, data, n);
    if (wrote < 0 || (size_t)wrote > n) {
        at->dead = 1;
        return SIM_ERR;
    }
    if ((size_t)wrote < n) {
        memcpy(at->tx, (const char *)data + wrote, n - (size_t)wrote);
        at->tx_len = n - (size_t)wrote;
        at->tx_off = 0;
    }
    return SIM_OK;
}

static int timed_out(at_engine *at, at_event *ev) {
    int64_t now;
    if (!at->pending) {
        return 0;
    }
    now = at->io->mono_ms(at->io->ctx);
    if (now < at->deadline) {
        return 0;
    }
    at->pending = 0;
    at->tx_len = 0;
    at->tx_off = 0;
    ev->kind = AT_TIMEOUT;
    ev->code = -1;
    sim_copy(ev->text, sizeof ev->text, "timeout");
    return 1;
}

static void append_read(at_engine *at, const char *bytes, size_t n) {
    if (n == 0) {
        return;
    }
    memcpy(at->hold + at->hold_len, bytes, n);
    at->hold_len += n;
}

at_engine *at_new(const platform *io) {
    at_engine *at;
    if (io == NULL) {
        return NULL;
    }
    at = sim_alloc(sizeof *at);
    if (at == NULL) {
        return NULL;
    }
    at->io = io;
    at->fd = -1;
    return at;
}

void at_close(at_engine *at) {
    if (at == NULL) {
        return;
    }
    sim_free(at);
}

void at_reset(at_engine *at) {
    const platform *io;
    int fd;
    if (at == NULL) {
        return;
    }
    io = at->io;
    fd = at->fd;
    memset(at, 0, sizeof *at);
    at->io = io;
    at->fd = fd;
}

void at_bind(at_engine *at, int fd) {
    if (at == NULL) {
        return;
    }
    at->fd = fd;
    at->dead = 0;
}

int at_busy(const at_engine *at) {
    if (at == NULL) {
        return 0;
    }
    return at->pending;
}

int at_paused(const at_engine *at) {
    if (at == NULL) {
        return 0;
    }
    return at->transparent;
}

void at_set_transparent(at_engine *at, int on) {
    if (at == NULL) {
        return;
    }
    at->transparent = on ? 1 : 0;
    if (on) {
        at->pending = 0;
        at->payload_on = 0;
        at->payload_left = 0;
        at->tx_len = 0;
        at->tx_off = 0;
    } else {
        session_at_clear(at);
    }
}

sim_status at_want_payload(at_engine *at, size_t n) {
    if (at == NULL) {
        return SIM_ERR;
    }
    if (at->transparent) {
        return SIM_BUSY;
    }
    if (n == 0) {
        at->payload_on = 0;
        at->payload_left = 0;
        return SIM_OK;
    }
    if (n > AT_PAYLOAD_MAX) {
        return SIM_ERR;
    }
    if (at->payload_on) {
        return SIM_BUSY;
    }
    at->payload_on = 1;
    at->payload_left = n;
    return SIM_OK;
}

sim_status at_command(at_engine *at, const char *cmd, int timeout_ms) {
    char frame[SIM_CMD_LEN + 1];
    size_t len;
    sim_status st;
    if (at == NULL || cmd == NULL || cmd[0] == '\0') {
        return SIM_ERR;
    }
    if (strchr(cmd, '\r') != NULL || strchr(cmd, '\n') != NULL) {
        return SIM_ERR;
    }
    len = strlen(cmd);
    if (len >= SIM_CMD_LEN) {
        return SIM_ERR;
    }
    if (session_at_hold(at) || at->transparent || at->pending || at->payload_on) {
        return SIM_BUSY;
    }
    if (at->dead || at->io->mono_ms == NULL) {
        return SIM_ERR;
    }
    if (timeout_ms < 0 || timeout_ms > AT_TIMEOUT_MAX) {
        return SIM_ERR;
    }
    memcpy(frame, cmd, len);
    frame[len] = '\r';
    st = start_tx(at, frame, len + 1);
    if (st != SIM_OK) {
        return st;
    }
    sim_copy(at->cmd, sizeof at->cmd, cmd);
    at->pending = 1;
    at->deadline = at->io->mono_ms(at->io->ctx) + timeout_ms;
    return SIM_OK;
}

sim_status at_payload(at_engine *at, const void *data, size_t n) {
    if (at == NULL || (data == NULL && n > 0)) {
        return SIM_ERR;
    }
    if (!at->pending) {
        return SIM_ERR;
    }
    if (at->tx_off < at->tx_len) {
        return SIM_BUSY;
    }
    return start_tx(at, data, n);
}

sim_status at_write(at_engine *at, const void *data, size_t n) {
    if (at == NULL || (data == NULL && n > 0)) {
        return SIM_ERR;
    }
    if (at->pending || at->dead) {
        return SIM_BUSY;
    }
    if (at->tx_off < at->tx_len) {
        return SIM_BUSY;
    }
    return start_tx(at, data, n);
}

int at_poll(at_engine *at, at_event *ev) {
    char scratch[AT_READ];
    int n;
    if (at == NULL || ev == NULL) {
        return -1;
    }
    memset(ev, 0, sizeof *ev);
    ev->code = -1;
    session_at_hold(at);
    if (at->dead) {
        return 0;
    }
    if (flush_tx(at, ev)) {
        return 1;
    }
    if (at->tx_off < at->tx_len) {
        return timed_out(at, ev);
    }
    if (parse_hold(at, ev, 0)) {
        return 1;
    }
    if (at->fd < 0) {
        return timed_out(at, ev);
    }
    if (at->io->serial_read == NULL) {
        at->dead = 1;
        at->pending = 0;
        ev->kind = AT_IO;
        ev->code = -1;
        sim_copy(ev->text, sizeof ev->text, "read failed");
        return 1;
    }
    n = at->io->serial_read(at->io->ctx, at->fd, scratch, sizeof scratch, 0);
    if (n < 0 || (size_t)n > sizeof scratch) {
        at->dead = 1;
        at->pending = 0;
        ev->kind = AT_IO;
        ev->code = -1;
        sim_copy(ev->text, sizeof ev->text, "read failed");
        return 1;
    }
    append_read(at, scratch, (size_t)n);
    if (parse_hold(at, ev, 0)) {
        return 1;
    }
    if (at->hold_len > 0) {
        if (parse_hold(at, ev, 1)) {
            return 1;
        }
    }
    return timed_out(at, ev);
}
