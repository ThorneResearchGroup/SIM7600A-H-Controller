#define _GNU_SOURCE

#include "posix_internal.h"

void platform_posix_init(platform *out, posix_state *state) {
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof *out);
    out->ctx = state;
    out->mono_ms = posix_mono;
    out->iso_utc = posix_iso;
    out->serial_open = posix_serial_open;
    out->serial_close = posix_serial_close;
    out->serial_write = posix_serial_write;
    out->serial_read = posix_serial_read;
    out->read_file = posix_read_file;
    out->write_file = posix_write_file;
    out->append_file = posix_append_file;
    out->mkdirs = posix_mkdirs;
    out->rename_path = posix_rename;
    out->file_size = posix_file_size;
    out->list_dir = posix_list_dir;
    out->canon_path = posix_canon_path;
    out->spawn = posix_spawn;
    out->read_fd = posix_read_fd;
    out->signal_pid = posix_signal;
    out->wait_pid = posix_wait;
    out->close_fd = posix_close_fd;
    out->pcm_open = posix_pcm_open;
    out->pcm_write = posix_pcm_write;
    out->pcm_read = posix_pcm_read;
    out->pcm_close = posix_pcm_close;
    out->audio_devices = posix_audio_devices;
    out->start_gnss = posix_start_gnss;
    out->stop_gnss = posix_stop_gnss;
    out->start_pcm = posix_start_pcm;
    out->stop_pcm = posix_stop_pcm;
    out->play_wav = posix_play_wav;
    out->wait_fd = posix_wait_fd;
    out->chime = posix_chime;
}

posix_state *posix_state_new(void) {
    return calloc(1, sizeof(posix_state));
}

void posix_state_free(posix_state *state) {
    if (state == NULL) {
        return;
    }
    stop_wav_play(state);
    posix_stop_gnss(state);
    posix_stop_pcm(state);
    posix_pcm_close(state);
    free(state);
}
