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

#endif
