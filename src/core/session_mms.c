#define _XOPEN_SOURCE 700

#include "session_internal.h"

#include "sim7600/alloc.h"
#include "sim7600/at.h"
#include "sim7600/log.h"
#include "sim7600/mm.h"
#include "sim7600/mms.h"
#include "sim7600/pdu.h"
#include "sim7600/ports.h"
#include "sim7600/sms.h"
#include "sim7600/str.h"
#include "sim7600/text.h"
#include "sim7600/wav.h"

#include <gio/gio.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

void free_mms_body(session *s) {
    sim_free(s->mms_body);
    s->mms_body = NULL;
    s->mms_body_len = 0;
    s->mms_body_at = -1;
}

void mms_mark_failed(session *s, const char *err) {
    if (s->db != NULL && s->mms_id > 0) {
        store_update_message(s->db, s->mms_id, "failed", "");
    }
    emit(s, EV_ERROR, err != NULL && err[0] != '\0' ? err : "Modem command failed", NULL, 0, 0, 0);
    emit(s, EV_REFRESH, NULL, NULL, 0, 0, s->mms_id);
    free_mms_body(s);
    s->mms_post = 0;
}

static void mms_queue_delete(session *s) {
    int i;
    if (s->sync_mem == 2) {
        s->mms_nindex = 0;
        return;
    }
    for (i = 0; i < s->mms_nindex; i++) {
        queue_push(s->delq, &s->del_n, MAINT_MAX, s->mms_indexes[i]);
    }
    s->mms_nindex = 0;
}

static void mms_note(session *s, const char *body) {
    char who[SIM_NAME_MAX];
    char line[128];
    int focused = numbers_same(s->focus_peer, s->mms_peer);
    if (s->db != NULL) {
        store_set_unread(s->db, s->mms_peer, focused ? 0 : 1);
    }
    log_sms_line(s->mms_peer, body != NULL ? strlen(body) : 0, line, sizeof line);
    log_msg(s, line);
    if (notify_should(focused)) {
        contact_label(s, s->mms_peer, who, sizeof who);
        emit(s, EV_NOTIFY, who, s->mms_peer, 0, 0, s->mms_id);
    }
    emit(s, EV_REFRESH, NULL, NULL, 0, 0, 0);
}

void mms_store_fallback(session *s, const char *err) {
    char when[40];
    const char *why = err != NULL && err[0] != '\0' ? err : "Picture message";
    if (s->mms_stored) {
        return;
    }
    iso_now(s, when, sizeof when);
    if (when[0] == '\0') {
        sim_copy(when, sizeof when, "1970-01-01T00:00:00Z");
    }
    if (s->db == NULL || s->mms_peer[0] == '\0' ||
        store_add_message(s->db, s->mms_peer, "in", "Picture message", when, "received", 1, "", &s->mms_id) != SIM_OK) {
        emit(s, EV_ERROR, why, NULL, 0, 0, 0);
        return;
    }
    s->mms_stored = 1;
    mms_queue_delete(s);
    emit(s, EV_ERROR, why, NULL, 0, 0, 0);
    mms_note(s, "Picture message");
}

static void mms_store_picture(session *s, const char *body, const char *image, const char *err) {
    char when[40];
    const char *use_image = image != NULL ? image : "";
    if (s->mms_stored) {
        return;
    }
    iso_now(s, when, sizeof when);
    if (when[0] == '\0') {
        sim_copy(when, sizeof when, "1970-01-01T00:00:00Z");
    }
    if (s->db == NULL || s->mms_peer[0] == '\0' || body == NULL || body[0] == '\0' ||
        store_add_mms(s->db, s->mms_peer, body, use_image, when, &s->mms_id) != SIM_OK) {
        mms_store_fallback(s, err != NULL && err[0] != '\0' ? err : "Could not save the picture");
        return;
    }
    s->mms_stored = 1;
    mms_queue_delete(s);
    if (err != NULL && err[0] != '\0') {
        emit(s, EV_ERROR, err, NULL, 0, 0, 0);
    }
    mms_note(s, body);
}

static int save_picture(session *s, const uint8_t *img, size_t n, int kind, char *path, size_t path_n) {
    char dir[SIM_PATH_MAX];
    const char *ext = "gif";
    int64_t stamp = 0;
    int wrote;
    FILE *fp;
    if (kind == MMS_IMG_JPEG) {
        ext = "jpg";
    } else if (kind == MMS_IMG_PNG) {
        ext = "png";
    }
    if (s->cfg.data_dir[0] == '\0' || img == NULL || n == 0 || path == NULL || path_n == 0) {
        return -1;
    }
    wrote = snprintf(dir, sizeof dir, "%s/pictures", s->cfg.data_dir);
    if (wrote < 0 || (size_t)wrote >= sizeof dir) {
        return -1;
    }
    if (s->io.mkdirs != NULL && s->io.mkdirs(s->io.ctx, dir, 0700) != 0) {
        return -1;
    }
    if (s->io.mono_ms != NULL) {
        stamp = s->io.mono_ms(s->io.ctx);
    }
    s->mms_seq++;
    wrote = snprintf(path, path_n, "%s/%lld-%d.%s", dir, (long long)stamp, s->mms_seq, ext);
    if (wrote < 0 || (size_t)wrote >= path_n) {
        return -1;
    }
    if (s->io.write_file != NULL) {
        return s->io.write_file(s->io.ctx, path, img, n, 0600) == 0 ? 0 : -1;
    }
    fp = fopen(path, "wb");
    if (fp == NULL) {
        return -1;
    }
    if (fwrite(img, 1, n, fp) != n) {
        fclose(fp);
        remove(path);
        return -1;
    }
    if (fclose(fp) != 0) {
        remove(path);
        return -1;
    }
    chmod(path, 0600);
    return 0;
}

void mms_finish_http(session *s) {
    mms_picture pic;
    char path[SIM_PATH_MAX];
    path[0] = '\0';
    if (s->mms_stored) {
        return;
    }
    if (s->http == NULL || s->http_len == 0 || mms_retrieve((const uint8_t *)s->http, s->http_len, &pic) != SIM_OK) {
        mms_store_fallback(s, "Could not read the picture message");
        return;
    }
    if (pic.image != NULL && pic.image_len > 0 &&
        save_picture(s, pic.image, pic.image_len, pic.image_kind, path, sizeof path) != 0) {
        mms_store_picture(s, pic.text, "", "Could not save the picture");
        return;
    }
    mms_store_picture(s, pic.text, path, NULL);
}

static void mms_take_indexes(session *s, const int *indexes, int nindex) {
    int i;
    s->mms_nindex = 0;
    if (indexes == NULL || nindex <= 0) {
        return;
    }
    if (nindex > SIM_PARTS_MAX) {
        nindex = SIM_PARTS_MAX;
    }
    for (i = 0; i < nindex; i++) {
        s->mms_indexes[i] = indexes[i];
    }
    s->mms_nindex = nindex;
}

static void mms_enqueue(session *s, int bring, int kind, const char *url) {
    mms_job *job;
    if (s->mms_q_n >= MMS_Q) {
        mms_store_fallback(s, "Picture message");
        return;
    }
    job = &s->mms_q[s->mms_q_n];
    memset(job, 0, sizeof(*job));
    job->bring = bring;
    job->kind = kind;
    job->nindex = s->mms_nindex;
    if (s->mms_nindex > 0) {
        memcpy(job->indexes, s->mms_indexes, (size_t)s->mms_nindex * sizeof job->indexes[0]);
    }
    sim_copy(job->peer, sizeof job->peer, s->mms_peer);
    sim_copy(job->url, sizeof job->url, url);
    s->mms_q_n++;
    s->mms_nindex = 0;
}

int start_mms_http(session *s) {
    cmd_list list;
    sim_status st;
    commands_reset(s);
    http_reset(s);
    s->mms_fetch = 1;
    s->mms_step = 2;
    st = http_form("GET", s->mms_url, NULL, NULL, &list);
    if (st != SIM_OK) {
        s->mms_fetch = 0;
        mms_store_fallback(s, st == SIM_TRUNCATED ? "HTTP body is too long" : "HTTP request was rejected");
        return -1;
    }
    adopt_list(s, &list, 60000);
    return begin_filled(s, ACT_MMS) == 0 ? 0 : -1;
}

int start_mms_down(session *s) {
    cmd_list list;
    commands_reset(s);
    s->mms_fetch = 0;
    s->mms_step = 3;
    if (data_down_plan(s->mms_kind, &list) != SIM_OK) {
        return -1;
    }
    adopt_list(s, &list, 30000);
    return begin_filled(s, ACT_MMS) == 0 ? 0 : -1;
}

int mms_finish_send(session *s) {
    int ok = 0;
    if (s->http != NULL && s->http_len > 0 && mms_send_status((const uint8_t *)s->http, s->http_len) == SIM_OK) {
        ok = 1;
    }
    if (s->db != NULL && s->mms_id > 0) {
        store_update_message(s->db, s->mms_id, ok ? "sent" : "failed", "");
    }
    if (!ok) {
        emit(s, EV_ERROR, "Picture was rejected", NULL, 0, 0, 0);
    }
    emit(s, EV_REFRESH, NULL, NULL, 0, 0, s->mms_id);
    free_mms_body(s);
    s->mms_post = 0;
    return ok;
}

int start_mms_post(session *s) {
    cmd_list list;
    sim_status st;
    const char *why;
    int rc;
    if (s->mms_body == NULL || s->mms_body_len == 0 || s->mms_body_len > (size_t)300 * 1024) {
        mms_mark_failed(s, "The picture is too large");
        return -1;
    }
    commands_reset(s);
    http_reset(s);
    s->mms_post = 1;
    s->mms_fetch = 0;
    s->mms_step = 2;
    st = http_form_body("POST", s->cfg.mmsc, "application/vnd.wap.mms-message", s->mms_body, (int)s->mms_body_len,
                        s->cfg.mms_proxy, &list);
    if (st != SIM_OK) {
        why = (s->cfg.mms_proxy[0] != '\0') ? "MMS proxy is not valid" : "HTTP request was rejected";
        mms_mark_failed(s, why);
        return -1;
    }
    adopt_list(s, &list, 60000);
    s->mms_body_at = list.prompt;
    log_msg(s, s->cfg.mmsc);
    rc = begin_filled(s, ACT_MMS);
    if (rc != 0 && s->mms_post) {
        mms_mark_failed(s, "Could not build the picture");
    }
    return rc == 0 ? 0 : -1;
}

static void mms_begin_job(session *s, const mms_job *job) {
    cmd_list list;
    s->mms_on = 1;
    s->mms_stored = 0;
    s->mms_fetch = 0;
    s->mms_bring = job->bring;
    s->mms_kind = job->kind;
    s->mms_id = 0;
    sim_copy(s->mms_peer, sizeof s->mms_peer, job->peer);
    sim_copy(s->mms_url, sizeof s->mms_url, job->url);
    mms_take_indexes(s, job->indexes, job->nindex);
    if (job->bring) {
        if (data_up_plan(&s->cfg, job->kind, &list) != SIM_OK) {
            mms_store_fallback(s, "Could not build the data commands");
            s->mms_on = 0;
            return;
        }
        commands_reset(s);
        http_reset(s);
        s->mms_step = 1;
        adopt_list(s, &list, 60000);
        if (begin_filled(s, ACT_MMS) != 0 && !s->mms_stored) {
            mms_store_fallback(s, "AT command was rejected");
            s->mms_on = 0;
        }
        return;
    }
    if (start_mms_http(s) != 0) {
        s->mms_on = 0;
    }
}

void try_mms(session *s) {
    mms_job job;
    if (s->mms_on || s->mms_q_n <= 0) {
        return;
    }
    if (s->phase != PH_READY || !s->info.connected || s->pin_wait || s->info.paused) {
        return;
    }
    if (s->req_count > 0 || (s->at != NULL && at_busy(s->at))) {
        return;
    }
    job = s->mms_q[0];
    if (s->mms_q_n > 1) {
        memmove(&s->mms_q[0], &s->mms_q[1], (size_t)(s->mms_q_n - 1) * sizeof s->mms_q[0]);
    }
    s->mms_q_n--;
    mms_begin_job(s, &job);
}

void begin_picture(session *s, const pdu_message *msg, const int *indexes, int nindex) {
    char url[MMS_URL];
    char from[64];
    char norm[SIM_NUM_MAX];
    int bring;
    mms_take_indexes(s, indexes, nindex);
    s->mms_stored = 0;
    s->mms_id = 0;
    url[0] = '\0';
    from[0] = '\0';
    if (mms_notification(msg->ud_raw, (size_t)msg->ud_raw_len, url, sizeof url, from, sizeof from) != SIM_OK ||
        url[0] == '\0') {
        sim_copy(s->mms_peer, sizeof s->mms_peer, msg->number);
        mms_store_fallback(s, "Could not read the picture message");
        return;
    }
    if (number_normalize(from, norm, sizeof norm) == SIM_OK) {
        sim_copy(s->mms_peer, sizeof s->mms_peer, norm);
    } else {
        sim_copy(s->mms_peer, sizeof s->mms_peer, msg->number);
    }
    if (s->mms_peer[0] == '\0') {
        return;
    }
    if (s->info.data_up && !s->info.data_internal) {
        mms_store_fallback(s, "Start the modem data stack first");
        return;
    }
    if (!s->info.data_internal && s->internal_kind != 1 && s->internal_kind != 2) {
        mms_store_fallback(s, "This modem does not support that tool");
        return;
    }
    bring = s->info.data_internal ? 0 : 1;
    mms_enqueue(s, bring, s->internal_kind, url);
}

#define MMS_POST_MAX ((size_t)300 * 1024)

static int load_picture_file(session *s, const char *path, uint8_t **out, size_t *out_n) {
    int64_t sz = 0;
    size_t got = 0;
    uint8_t *buf;
    if (path == NULL || path[0] == '\0' || s->io.file_size == NULL || s->io.read_file == NULL) {
        return -1;
    }
    if (s->io.file_size(s->io.ctx, path, &sz) != 0 || sz <= 0) {
        return -1;
    }
    if ((uint64_t)sz > MMS_POST_MAX) {
        return -2;
    }
    buf = sim_alloc((size_t)sz + 1);
    if (buf == NULL) {
        return -1;
    }
    if (s->io.read_file(s->io.ctx, path, (char *)buf, (size_t)sz + 1, &got) != 0 || got == 0 || got > MMS_POST_MAX) {
        sim_free(buf);
        return got > MMS_POST_MAX ? -2 : -1;
    }
    *out = buf;
    *out_n = got;
    return 0;
}

static int image_kind_file(const uint8_t *b, size_t n, const char *path) {
    const char *dot = NULL;
    const char *name = path;
    if (b != NULL && n >= 6 && (memcmp(b, "GIF89a", 6) == 0 || memcmp(b, "GIF87a", 6) == 0)) {
        return MMS_IMG_GIF;
    }
    if (b != NULL && n >= 3 && b[0] == 0xff && b[1] == 0xd8 && b[2] == 0xff) {
        return MMS_IMG_JPEG;
    }
    if (b != NULL && n >= 8 && b[0] == 0x89 && memcmp(b + 1, "PNG\r\n\x1a\n", 7) == 0) {
        return MMS_IMG_PNG;
    }
    if (name != NULL) {
        dot = strrchr(name, '.');
    }
    if (dot == NULL) {
        return MMS_IMG_NONE;
    }
    if (sim_eq(dot, ".gif") || sim_eq(dot, ".GIF")) {
        return MMS_IMG_GIF;
    }
    if (sim_eq(dot, ".jpg") || sim_eq(dot, ".jpeg") || sim_eq(dot, ".JPG") || sim_eq(dot, ".JPEG")) {
        return MMS_IMG_JPEG;
    }
    if (sim_eq(dot, ".png") || sim_eq(dot, ".PNG")) {
        return MMS_IMG_PNG;
    }
    return MMS_IMG_NONE;
}

static const char *image_mime(const char *path) {
    const char *dot = NULL;
    if (path != NULL) {
        dot = strrchr(path, '.');
    }
    if (dot == NULL) {
        return "application/octet-stream";
    }
    if (sim_eq(dot, ".gif") || sim_eq(dot, ".GIF")) {
        return "image/gif";
    }
    if (sim_eq(dot, ".jpg") || sim_eq(dot, ".jpeg") || sim_eq(dot, ".JPG") || sim_eq(dot, ".JPEG")) {
        return "image/jpeg";
    }
    if (sim_eq(dot, ".png") || sim_eq(dot, ".PNG")) {
        return "image/png";
    }
    return "application/octet-stream";
}

/* SendMessage fails closed when org.ofono.mms is not on the session bus. */
static sim_status mms_dbus_send(const char *to, const char *text, const char *image_path) {
    char service[64];
    char iface[64];
    char method[32];
    GDBusConnection *bus;
    GError *gerr = NULL;
    GVariant *reply;
    GVariantBuilder recipients;
    GVariantBuilder options;
    GVariantBuilder attachments;
    const char *use_text = text != NULL ? text : "";
    const char *use_path = image_path != NULL ? image_path : "";
    if (mms_send_request(to, use_text, use_path, service, sizeof service, iface, sizeof iface, method, sizeof method) !=
        SIM_OK) {
        return SIM_ERR;
    }
    bus = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, &gerr);
    if (bus == NULL) {
        g_clear_error(&gerr);
        return SIM_ERR;
    }
    g_variant_builder_init(&recipients, G_VARIANT_TYPE("as"));
    g_variant_builder_add(&recipients, "s", to);
    g_variant_builder_init(&options, G_VARIANT_TYPE("a{sv}"));
    if (use_text[0] != '\0') {
        g_variant_builder_add(&options, "{sv}", "Subject", g_variant_new_string(use_text));
    }
    g_variant_builder_init(&attachments, G_VARIANT_TYPE("a(sss)"));
    if (use_path[0] != '\0') {
        g_variant_builder_add(&attachments, "(sss)", "1", image_mime(use_path), use_path);
    }
    reply = g_dbus_connection_call_sync(bus, service, "/org/ofono/mms", iface, method,
                                        g_variant_new("(asva(sss))", &recipients, g_variant_builder_end(&options),
                                                      &attachments),
                                        G_VARIANT_TYPE("(o)"), G_DBUS_CALL_FLAGS_NO_AUTO_START, 1500, NULL, &gerr);
    g_object_unref(bus);
    if (reply == NULL) {
        g_clear_error(&gerr);
        return SIM_ERR;
    }
    g_variant_unref(reply);
    return SIM_OK;
}

void send_outgoing_mms(session *s, const sim_request *req) {
    char number[SIM_NUM_MAX];
    char when[40];
    char path[SIM_PATH_MAX];
    uint8_t *img = NULL;
    size_t img_n = 0;
    int kind;
    int loaded;
    if (norm_or_error(s, req->extra, number, sizeof number) != 0) {
        return;
    }
    loaded = load_picture_file(s, req->path, &img, &img_n);
    if (loaded == -2) {
        emit(s, EV_ERROR, "The picture is too large", NULL, 0, 0, 0);
        return;
    }
    if (loaded != 0) {
        emit(s, EV_ERROR, "Could not read the picture", NULL, 0, 0, 0);
        return;
    }
    kind = image_kind_file(img, img_n, req->path);
    if (kind == MMS_IMG_NONE) {
        sim_free(img);
        emit(s, EV_ERROR, "The picture is not a png, jpeg, or gif", NULL, 0, 0, 0);
        return;
    }
    path[0] = '\0';
    if (save_picture(s, img, img_n, kind, path, sizeof path) != 0) {
        sim_free(img);
        emit(s, EV_ERROR, "Could not save the picture", NULL, 0, 0, 0);
        return;
    }
    iso_now(s, when, sizeof when);
    if (when[0] == '\0') {
        sim_copy(when, sizeof when, "1970-01-01T00:00:00Z");
    }
    s->mms_id = 0;
    if (s->db == NULL || store_add_outgoing_mms(s->db, number, req->text, path, when, &s->mms_id) != SIM_OK) {
        sim_free(img);
        emit(s, EV_ERROR, "Could not store the outgoing picture", NULL, 0, 0, 0);
        return;
    }
    sim_copy(s->mms_peer, sizeof s->mms_peer, number);
    s->mms_stored = 1;
    emit(s, EV_REFRESH, NULL, NULL, 0, 0, s->mms_id);
    sim_free(img);
    if (s->cfg.mmsc[0] == '\0') {
        mms_mark_failed(s, "Set the MMSC address in Settings");
        return;
    }
    if (s->info.data_up && !s->info.data_internal) {
        mms_mark_failed(s, "Start the modem data stack first");
        return;
    }
    if (!s->info.data_internal && s->internal_kind != 1 && s->internal_kind != 2) {
        mms_mark_failed(s, "This modem does not support that tool");
        return;
    }
    if (mms_dbus_send(number, req->text, path) != SIM_OK) {
        mms_mark_failed(s, "MMS service is not available");
        return;
    }
    if (s->db != NULL && s->mms_id > 0) {
        store_update_message(s->db, s->mms_id, "sent", "");
    }
    emit(s, EV_REFRESH, NULL, NULL, 0, 0, s->mms_id);
}
