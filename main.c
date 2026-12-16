#include "ipc.h"
#include "node.h"
#include "tuimerge.h"
#include "workspace.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

static int ipc_connect_daemon() {
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    struct sockaddr_un addr = {0};
    addr.sun_family = AF_UNIX;
    get_ipc_sock_path(addr.sun_path, sizeof(addr.sun_path));

    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static int send_cmd(const char *cmd) {
    int fd = ipc_connect_daemon();
    if (fd < 0) {
        fprintf(stderr, "[fail] daemon not running (start with: weave up)\n");
        return -1;
    }

    size_t len = strlen(cmd);
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = write(fd, cmd + sent, len - sent);
        if (n <= 0) {
            perror("[fail] ipc write");
            close(fd);
            return -1;
        }
        sent += (size_t)n;
    }

    char buf[1024];
    ssize_t n;
    while ((n = read(fd, buf, sizeof(buf) - 1)) > 0) {
        buf[n] = '\0';
        fputs(buf, stdout);
    }

    close(fd);
    return 0;
}

static int enter_workspace_root() {
    char root[1024];
    if (weave_ws_find_root(root, sizeof(root)) < 0 || chdir(root) < 0) {
        fprintf(stderr, "[fail] not a weave workspace (run: weave init)\n");
        return -1;
    }
    return 0;
}

static void print_usage() {
    printf("usage: weave <command> [args]\n"
           " init   initialize .weave workspace in current directory\n"
           " up [--fg] [id]     start weave daemon (--fg stays in foreground)\n"
           " down   stop weave daemon\n"
           " status show version, peers, and pending conflicts\n"
           " peers  list discovered peers\n"
           " discover   broadcast LAN discovery\n"
           " sync <file>    propose & sync file with peers\n"
           " merge <file>   resolve pending conflicts for file in TUI\n"
           );
}

int main(int argc, char **argv) {
    if (argc < 2) {
        print_usage();
        return 1;
    }

    const char *cmd = argv[1];

    if (strcmp(cmd, "init") == 0) {
        if (weave_ws_init() < 0) return 1;
        printf("[ok] inititalized .weave workspace\n");
        return 0;
    }
    if (strcmp(cmd, "up") == 0) {
        if (enter_workspace_root() < 0) return 1;
        int probe = ipc_connect_daemon();
        if (probe >= 0) {
            close(probe);
            printf("[ok] weave daemon is already running\n");
            return 0;
        }
        int fg = 0;
        const char *node_id = NULL;
        for (int i = 2; i < argc; i++) {
            if (strcmp(argv[i], "--fg") == 0) fg = 1;
            else node_id = argv[i];
        }
        return weave_daemon(fg, node_id);
    }

    if (enter_workspace_root() < 0) return 1;

    if (strcmp(cmd, "down") == 0) {
        return send_cmd("quit") < 0 ? 1 : 0;
    }

    if (strcmp(cmd, "status") == 0 || strcmp(cmd, "peers") == 0 || strcmp(cmd, "discover") == 0) {
        return send_cmd(cmd) < 0 ? 1 : 0;
    }

    if (strcmp(cmd, "sync") == 0) {
        if (argc < 3) {
            fprintf(stderr, "usage: weave sync <file>\n");
            return 1;
        }
        char buf[256];
        int n = snprintf(buf, sizeof(buf), "sync %s", argv[2]);
        if (n < 0 || n >= (int)sizeof(buf)) {
            fprintf(stderr, "[fail] path too long\n");
            return 1;
        }
        return send_cmd(buf) < 0 ? 1 : 0;
    }
    if (strcmp(cmd, "merge") == 0) {
        if (argc < 3) {
            fprintf(stderr, "usage: weave sync <file>\n");
            return 1;
        }
        char buf[256];
        int n = snprintf(buf, sizeof(buf), "sync %s", argv[2]);
        if (n < 0 || n >= (int)sizeof(buf)) {
            fprintf(stderr, "[fail] path too long\n");
            return 1;
        }

        return send_cmd(buf) < 0 ? 1 : 0;
    }
    if (strcmp(cmd, "merge") == 0) {
        if (argc < 3) {
            fprintf(stderr, "usage: weave merge <file>\n");
            return 1;
        }
        const char *file = argv[2];
        if (weave_validate_relpath(file) < 0) {
            fprintf(stderr, "[fail] invalid relative path: %s\n", file);
            return 1;
        }
        char inc_path[512];
        char base_path[512];
        if (snprintf(inc_path, sizeof(inc_path), "%s/%s", WEAVE_INCOMING_DIR, file) >= (int)sizeof(inc_path) ||
            snprintf(base_path, sizeof(base_path), "%s/%s", WEAVE_BASE_DIR, file) >= (int)sizeof(base_path)) {
            fprintf(stderr, "[fail] path too long\n");
            return 1;
        }
        if (access(inc_path, F_OK) != 0) {
            fprintf(stderr, "[fail] no pending incoming file at %s\n", inc_path);
            return 1;
        }
        const char *base_arg = (access(base_path, F_OK) == 0) ? base_path : NULL;
        int rc = tui_merge(base_arg, file, inc_path, file);
        if (rc == 0) {
            char msg[256];
            int n = snprintf(msg, sizeof(msg), "merged %s", file);
            if (n > 0 && n < (int)sizeof(msg)) {
                send_cmd(msg);
            }
            return 0;
        }
        return 1;
    }
}
