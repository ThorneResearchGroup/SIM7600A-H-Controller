#include "sim7600/modem.h"

#include "sim7600/str.h"

sim_status audio_plan(int use_pi, int have_pcm, int volume, cmd_list *out, char *note, size_t note_n) {
    char level[32];
    if (out == NULL) {
        return SIM_ERR;
    }
    cmd_list_init(out);
    if (note != NULL && note_n > 0) {
        note[0] = '\0';
    }
    if (volume < 0 || volume > 5) {
        return SIM_DENIED;
    }
    if (use_pi && !have_pcm) {
        if (note != NULL) {
            sim_copy(note, note_n, "PCM node is missing; leaving the headset jack");
        }
        use_pi = 0;
    }
    if (!use_pi && cmd_add(out, "AT+CSDVC=1") != SIM_OK) {
        return SIM_ERR;
    }
    sim_fmt(level, sizeof level, "AT+CLVL=%d", volume);
    return cmd_add(out, level);
}
