#define _POSIX_C_SOURCE 200112L

#include "sim7600/modem.h"

#include "modem_field.h"
#include "sim7600/str.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

const char *sock_cgnat_note(void) {
    return "This listens on the modem address. Carrier NAT often blocks inbound connections.";
}

sim_status sock_open_plan(const sock_request *req, cmd_list *out) {
    char host[160];
    char line[SIM_CMD_LEN];
    const char *proto;
    if (req == NULL || out == NULL) {
        return SIM_ERR;
    }
    if (req->link < 0 || req->link >= MODEM_LINKS_DEFAULT) {
        return SIM_DENIED;
    }
    cmd_list_init(out);
    if (req->listen && (req->tls || req->port < 1 || req->port > 65535)) {
        return SIM_DENIED;
    }
    if (req->tls) {
        sim_fmt(line, sizeof line, "AT+CSSLCFG=\"authmode\",%d,%d", req->link, req->verify ? 2 : 0);
        if (cmd_add(out, line) != SIM_OK) {
            return SIM_ERR;
        }
        if (req->ca[0] != '\0') {
            if (quoted_copy(req->ca, host, sizeof host) != 0) {
                return SIM_DENIED;
            }
            sim_fmt(line, sizeof line, "AT+CSSLCFG=\"cacert\",%d,%s", req->link, host);
            if (cmd_add(out, line) != SIM_OK) {
                return SIM_ERR;
            }
        }
        if (req->cert[0] != '\0') {
            if (quoted_copy(req->cert, host, sizeof host) != 0) {
                return SIM_DENIED;
            }
            sim_fmt(line, sizeof line, "AT+CSSLCFG=\"clientcert\",%d,%s", req->link, host);
            if (cmd_add(out, line) != SIM_OK) {
                return SIM_ERR;
            }
        }
    }
    if (req->transparent) {
        if (cmd_add(out, "AT+CIPMODE=1") != SIM_OK) {
            return SIM_ERR;
        }
    } else if (cmd_add(out, "AT+CIPMODE=0") != SIM_OK) {
        return SIM_ERR;
    }
    if (req->listen) {
        sim_fmt(line, sizeof line, "AT+CIPSERVER=1,%d", req->port);
        return cmd_add(out, line);
    }
    if (req->host[0] == '\0' || req->port <= 0 || req->port > 65535) {
        return SIM_DENIED;
    }
    if (quoted_copy(req->host, host, sizeof host) != 0) {
        return SIM_DENIED;
    }
    proto = req->udp ? "UDP" : "TCP";
    if (req->tls) {
        sim_fmt(line, sizeof line, "AT+CCHOPEN=%d,%s,%d,2", req->link, host, req->port);
    } else {
        sim_fmt(line, sizeof line, "AT+CIPOPEN=%d,\"%s\",%s,%d", req->link, proto, host, req->port);
    }
    return cmd_add(out, line);
}

sim_status sock_send_plan(int link, int nbytes, cmd_list *out) {
    char line[SIM_CMD_LEN];
    if (out == NULL || link < 0 || nbytes <= 0) {
        return SIM_ERR;
    }
    cmd_list_init(out);
    sim_fmt(line, sizeof line, "AT+CIPSEND=%d,%d", link, nbytes);
    out->prompt = 0;
    return cmd_add(out, line);
}

sim_status sock_close_plan(int link, cmd_list *out) {
    char line[SIM_CMD_LEN];
    if (out == NULL || link < 0) {
        return SIM_ERR;
    }
    cmd_list_init(out);
    sim_fmt(line, sizeof line, "AT+CIPCLOSE=%d", link);
    return cmd_add(out, line);
}

static int link_fd[MODEM_LINKS_DEFAULT];
static int link_ready;

static void links_ready(void) {
    int i;
    if (link_ready) {
        return;
    }
    for (i = 0; i < MODEM_LINKS_DEFAULT; i++) {
        link_fd[i] = -1;
    }
    link_ready = 1;
}

const char *data_modem_addr(void);

static int link_ok(int link) {
    return link >= 0 && link < MODEM_LINKS_DEFAULT;
}

static int modem_bind_addr(struct in_addr *out) {
    const char *ip = data_modem_addr();
    if (out == NULL || ip == NULL || inet_pton(AF_INET, ip, out) != 1) {
        return 0;
    }
    if (out->s_addr == htonl(INADDR_ANY)) {
        return 0;
    }
    return 1;
}

static void close_link(int link) {
    if (link_fd[link] >= 0) {
        close(link_fd[link]);
        link_fd[link] = -1;
    }
}

static sim_status resolve_v4(const char *host, int port, struct sockaddr_in *addr) {
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    int rc;
    memset(&hints, 0, sizeof hints);
    memset(addr, 0, sizeof *addr);
    if (host == NULL || host[0] == '\0' || port < 1 || port > 65535) {
        return SIM_DENIED;
    }
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_NUMERICHOST;
    rc = getaddrinfo(host, NULL, &hints, &res);
    if (rc != 0) {
        hints.ai_flags = 0;
        rc = getaddrinfo(host, NULL, &hints, &res);
    }
    if (rc != 0 || res == NULL) {
        if (res != NULL) {
            freeaddrinfo(res);
        }
        return SIM_ERR;
    }
    memcpy(addr, res->ai_addr, sizeof *addr);
    freeaddrinfo(res);
    addr->sin_port = htons((uint16_t)port);
    return SIM_OK;
}

static sim_status dial_fd(const struct sockaddr_in *addr, int udp, int *out_fd) {
    int fd;
    int flags;
    int rc;
    fd = socket(AF_INET, udp ? SOCK_DGRAM : SOCK_STREAM, 0);
    if (fd < 0) {
        return SIM_ERR;
    }
    flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) != 0) {
        close(fd);
        return SIM_ERR;
    }
    rc = connect(fd, (const struct sockaddr *)addr, sizeof *addr);
    if (rc != 0 && errno != EINPROGRESS) {
        close(fd);
        return SIM_ERR;
    }
    if (rc != 0) {
        struct pollfd pfd;
        int err = 0;
        socklen_t len = sizeof err;
        int pr;
        pfd.fd = fd;
        pfd.events = POLLOUT;
        do {
            pr = poll(&pfd, 1, 200);
        } while (pr < 0 && errno == EINTR);
        if (pr <= 0 || getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) != 0 || err != 0) {
            close(fd);
            return SIM_ERR;
        }
    }
    if (fcntl(fd, F_SETFL, flags) != 0) {
        close(fd);
        return SIM_ERR;
    }
    *out_fd = fd;
    return SIM_OK;
}

static sim_status listen_fd(int port, int udp, int *out_fd) {
    int fd;
    int on = 1;
    struct sockaddr_in addr;
    if (port < 1 || port > 65535) {
        return SIM_DENIED;
    }
    fd = socket(AF_INET, udp ? SOCK_DGRAM : SOCK_STREAM, 0);
    if (fd < 0) {
        return SIM_ERR;
    }
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    if (!modem_bind_addr(&addr.sin_addr)) {
        close(fd);
        return SIM_ERR;
    }
    addr.sin_port = htons((uint16_t)port);
    if (bind(fd, (struct sockaddr *)&addr, sizeof addr) != 0) {
        close(fd);
        return SIM_ERR;
    }
    if (!udp && listen(fd, 4) != 0) {
        close(fd);
        return SIM_ERR;
    }
    *out_fd = fd;
    return SIM_OK;
}

sim_status tcp_exchange(int op, const sock_request *req, const void *data, size_t data_len, uint8_t *out, size_t cap,
                        size_t *out_len) {
    struct sockaddr_in addr;
    sim_status st;
    int fd;
    links_ready();
    if (out_len != NULL) {
        *out_len = 0;
    }
    if (req == NULL || !link_ok(req->link)) {
        return req == NULL ? SIM_ERR : SIM_DENIED;
    }
    if (req->transparent && (op == SOCK_OP_OPEN || op == SOCK_OP_LISTEN ||
                             (req->listen && op != SOCK_OP_SEND && op != SOCK_OP_CLOSE))) {
        return SIM_DENIED;
    }
    if (op == SOCK_OP_CLOSE) {
        if (link_fd[req->link] < 0) {
            return SIM_ERR;
        }
        close_link(req->link);
        return SIM_OK;
    }
    if (op == SOCK_OP_SEND) {
        const char *bytes = data;
        size_t sent = 0;
        struct timeval tv;
        if (link_fd[req->link] < 0 || data == NULL || data_len == 0) {
            return SIM_ERR;
        }
        tv.tv_sec = 1;
        tv.tv_usec = 0;
        setsockopt(link_fd[req->link], SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
        while (sent < data_len) {
            ssize_t n = send(link_fd[req->link], bytes + sent, data_len - sent, 0);
            if (n < 0) {
                if (errno == EINTR) {
                    continue;
                }
                return SIM_ERR;
            }
            if (n == 0) {
                return SIM_ERR;
            }
            sent += (size_t)n;
        }
        if (out != NULL && cap > 0 && out_len != NULL) {
            struct pollfd pfd;
            int pr;
            pfd.fd = link_fd[req->link];
            pfd.events = POLLIN;
            do {
                pr = poll(&pfd, 1, 50);
            } while (pr < 0 && errno == EINTR);
            if (pr > 0 && (pfd.revents & POLLIN) != 0) {
                ssize_t n = recv(link_fd[req->link], out, cap, 0);
                if (n > 0) {
                    *out_len = (size_t)n;
                }
            }
        }
        return SIM_OK;
    }
    if (req->tls) {
        return SIM_DENIED;
    }
    if (op == SOCK_OP_LISTEN || req->listen) {
        if (req->tls) {
            return SIM_DENIED;
        }
        st = listen_fd(req->port, req->udp, &fd);
        if (st != SIM_OK) {
            return st;
        }
        close_link(req->link);
        link_fd[req->link] = fd;
        return SIM_OK;
    }
    if (op != SOCK_OP_OPEN) {
        return SIM_ERR;
    }
    st = resolve_v4(req->host, req->port, &addr);
    if (st != SIM_OK) {
        return st;
    }
    st = dial_fd(&addr, req->udp, &fd);
    if (st != SIM_OK) {
        return st;
    }
    close_link(req->link);
    link_fd[req->link] = fd;
    return SIM_OK;
}
