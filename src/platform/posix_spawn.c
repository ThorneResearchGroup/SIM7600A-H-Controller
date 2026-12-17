#define _GNU_SOURCE

#include "posix_internal.h"

static int executable(const char *path) {
    return path != NULL && path[0] != '\0' && access(path, X_OK) == 0;
}

static int find_exec(const char *name, char *out, size_t n) {
    const char *path;
    size_t name_len;
    if (name == NULL || name[0] == '\0' || out == NULL) {
        return -1;
    }
    name_len = strlen(name);
    if (strchr(name, '/') != NULL) {
        if (!executable(name)) {
            return -1;
        }
        sim_copy(out, n, name);
        return out[0] != '\0' ? 0 : -1;
    }
    path = getenv("PATH");
    if (path == NULL || path[0] == '\0') {
        path = "/usr/bin:/bin";
    }
    while (*path != '\0') {
        const char *colon = strchr(path, ':');
        size_t len = colon != NULL ? (size_t)(colon - path) : strlen(path);
        const char *dir = path;
        size_t dir_len = len;
        size_t sum;
        if (len == 0) {
            dir = ".";
            dir_len = 1;
        }
        /* dir + '/' + name + NUL must fit. A huge component can wrap the sum. */
        sum = dir_len + name_len;
        if (dir_len < n && name_len < n && sum >= dir_len && sum + 2 >= sum && sum + 2 < n) {
            memcpy(out, dir, dir_len);
            out[dir_len] = '/';
            memcpy(out + dir_len + 1, name, name_len + 1);
            if (executable(out)) {
                return 0;
            }
        }
        if (colon == NULL) {
            break;
        }
        path = colon + 1;
    }
    return -1;
}

int posix_spawn(void *ctx, char *const argv[], int *pid, int *out_fd) {
    char full[SIM_PATH_MAX];
    int pipes[2];
    pid_t child;
    (void)ctx;
    if (argv == NULL || argv[0] == NULL || pid == NULL || out_fd == NULL) {
        return -1;
    }
    if (find_exec(argv[0], full, sizeof full) != 0) {
        return -1;
    }
    if (pipe2(pipes, O_CLOEXEC) != 0) {
        return -1;
    }
    child = fork();
    if (child < 0) {
        close(pipes[0]);
        close(pipes[1]);
        return -1;
    }
    if (child == 0) {
        int devnull;
        dup2(pipes[1], STDOUT_FILENO);
        close(pipes[0]);
        close(pipes[1]);
        devnull = open("/dev/null", O_WRONLY);
        if (devnull >= 0) {
            dup2(devnull, STDERR_FILENO);
            if (devnull != STDERR_FILENO) {
                close(devnull);
            }
        }
        execv(full, argv);
        _exit(127);
    }
    close(pipes[1]);
    *pid = (int)child;
    *out_fd = pipes[0];
    return 0;
}

int posix_read_fd(void *ctx, int fd, char *buf, size_t n) {
    struct pollfd pfd;
    int pr;
    ssize_t got;
    (void)ctx;
    if (fd < 0 || buf == NULL || n == 0) {
        return -1;
    }
    pfd.fd = fd;
    pfd.events = POLLIN;
    pr = poll(&pfd, 1, 4000);
    if (pr <= 0) {
        return 0;
    }
    got = read(fd, buf, n);
    if (got < 0) {
        if (errno == EINTR || errno == EAGAIN) {
            return 0;
        }
        return -1;
    }
    return (int)got;
}

int posix_signal(void *ctx, int pid, int sig) {
    (void)ctx;
    if (pid <= 0) {
        return -1;
    }
    return kill(pid, sig) == 0 ? 0 : -1;
}

int posix_wait(void *ctx, int pid, int timeout_ms, int *status) {
    int64_t start;
    int local = 0;
    (void)ctx;
    if (pid <= 0) {
        return -1;
    }
    if (status == NULL) {
        status = &local;
    }
    start = posix_mono(NULL);
    for (;;) {
        int rc = waitpid(pid, status, WNOHANG);
        if (rc == pid) {
            if (WIFEXITED(*status)) {
                *status = WEXITSTATUS(*status);
            } else {
                *status = 1;
            }
            return 0;
        }
        if (rc < 0 && errno != EINTR) {
            return -1;
        }
        if (posix_mono(NULL) - start >= timeout_ms) {
            return -1;
        }
        usleep(10000);
    }
}

void posix_close_fd(void *ctx, int fd) {
    (void)ctx;
    if (fd >= 0) {
        close(fd);
    }
}
