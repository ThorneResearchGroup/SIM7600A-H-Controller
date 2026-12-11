#define _GNU_SOURCE

#include "posix_internal.h"

static speed_t baud_speed(int baud) {
    switch (baud) {
    case 9600:
        return B9600;
    case 19200:
        return B19200;
    case 38400:
        return B38400;
    case 57600:
        return B57600;
    case 115200:
        return B115200;
    case 230400:
        return B230400;
    case 460800:
        return B460800;
    case 921600:
        return B921600;
    default:
        return 0;
    }
}

int posix_serial_open(void *ctx, const char *path, int baud, int *fd_out) {
    speed_t speed;
    int fd;
    struct termios tio;
    (void)ctx;
    if (path == NULL || path[0] == '\0' || fd_out == NULL) {
        return -1;
    }
    speed = baud_speed(baud);
    if (speed == 0) {
        return -1;
    }
    fd = open(path, O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        return -1;
    }
    if (tcgetattr(fd, &tio) != 0) {
        close(fd);
        return -1;
    }
    cfmakeraw(&tio);
    cfsetispeed(&tio, speed);
    cfsetospeed(&tio, speed);
    tio.c_cflag |= (tcflag_t)(CLOCAL | CREAD);
    tio.c_cflag &= ~(tcflag_t)(CRTSCTS | CSTOPB);
    if (tcsetattr(fd, TCSANOW, &tio) != 0) {
        close(fd);
        return -1;
    }
    *fd_out = fd;
    return 0;
}

void posix_serial_close(void *ctx, int fd) {
    struct serial_struct ser;
    (void)ctx;
    if (fd < 0) {
        return;
    }
    if (ioctl(fd, TIOCGSERIAL, &ser) == 0) {
        ser.closing_wait = ASYNC_CLOSING_WAIT_NONE;
        (void)ioctl(fd, TIOCSSERIAL, &ser);
    }
    close(fd);
}

int posix_serial_write(void *ctx, int fd, const void *data, size_t n) {
    ssize_t wrote;
    (void)ctx;
    if (fd < 0 || (data == NULL && n > 0)) {
        return -1;
    }
    if (n == 0) {
        return 0;
    }
    wrote = write(fd, data, n);
    if (wrote < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            return 0;
        }
        return -1;
    }
    return (int)wrote;
}

int posix_serial_read(void *ctx, int fd, void *data, size_t n, int timeout_ms) {
    struct pollfd pfd;
    int pr;
    ssize_t got;
    (void)ctx;
    if (fd < 0 || data == NULL || n == 0) {
        return -1;
    }
    pfd.fd = fd;
    pfd.events = POLLIN;
    pr = poll(&pfd, 1, timeout_ms);
    if (pr == 0) {
        return 0;
    }
    if (pr < 0) {
        if (errno == EINTR) {
            return 0;
        }
        return -1;
    }
    if ((pfd.revents & (POLLHUP | POLLERR | POLLNVAL)) != 0) {
        return -1;
    }
    got = read(fd, data, n);
    if (got < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            return 0;
        }
        return -1;
    }
    if (got == 0) {
        return -1;
    }
    return (int)got;
}

int posix_wait_fd(void *ctx, int fd, int timeout_ms) {
    struct pollfd pfd;
    int rc;
    (void)ctx;
    if (fd < 0 || timeout_ms <= 0) {
        return 0;
    }
    pfd.fd = fd;
    pfd.events = POLLIN;
    pfd.revents = 0;
    do {
        rc = poll(&pfd, 1, timeout_ms);
    } while (rc < 0 && errno == EINTR);
    if (rc < 0) {
        return -1;
    }
    if (rc > 0 && (pfd.revents & (POLLHUP | POLLERR | POLLNVAL)) != 0) {
        return -1;
    }
    return rc;
}
