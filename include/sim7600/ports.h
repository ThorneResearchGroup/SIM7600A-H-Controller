#ifndef SIM7600_PORTS_H
#define SIM7600_PORTS_H

#include "sim7600/platform.h"
#include "sim7600/types.h"

#define PORT_SLOTS 8

typedef struct {
    char path[SIM_PATH_MAX];
    int iface;
    char usb[64];
    int at_ok;
    int sim7600;
    int nmea;
} port_probe;

typedef struct {
    char path[SIM_PATH_MAX];
    int iface;
    char usb[64];
} port_node;

typedef struct {
    char at[SIM_PATH_MAX];
    char gnss[SIM_PATH_MAX];
    char pcm[SIM_PATH_MAX];
    char diag[SIM_PATH_MAX];
    char netdev[32];
    char usb[64];
} port_choice;

typedef struct {
    port_node nodes[PORT_SLOTS];
    int n;
    char netdev[32];
    char usb[64];
} port_scan;

void ports_choose(const port_probe *rows, int n, port_choice *out);
sim_status ports_scan(const platform *io, const char *sysfs, port_scan *out);
sim_status ports_classify(const platform *io, const port_node *nodes, int n, int baud, port_choice *out);
sim_status ports_grant(const platform *io, const port_node *nodes, int n);
sim_status ports_modem_hub_port(const platform *io, const char *sysfs, const char *usb_name, char *out, size_t out_n);
int usb_cycle_due(int64_t now_ms, int64_t last_ms);
sim_status usb_cycle_allowed(const platform *io, const char *port_dir);
sim_status usb_port_remember(const platform *io, const char *data_dir, const char *port_dir);
sim_status usb_port_recall(const platform *io, const char *data_dir, char *out, size_t out_n);
sim_status usb_cycle_spawn(const platform *io, const char *port_dir);
sim_status usb_recover(const platform *io, const char *data_dir, const char *usb_name, int64_t now_ms, int64_t *last_ms,
                       char *port_out, size_t port_n);

#endif
