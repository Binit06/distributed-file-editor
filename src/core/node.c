// this node creates itself by giving it an id
// it then opens a port on your system to search for other devices on the same port
// every node it finds on the subnet with the same port open it tried to use the sync protocol with them
// this is a simple handshake protocol that does a syn + ack loop to update the tables on the new device id and there ip
// both nodes share data with each other which they have
// once a file is saved from a node a new sync is sent from the node to all other nodes in its connection
// each node does a diff to check for any changes and update the same for the user
// the node constantly looks for new nodes in the background on which it can share the data for making a loop
// this lookup is not be done using a while true loop but rather a daemon that just reacts to the changes to the nearby connections
// upon every save to the file each data is vector versioned so that the forward versions could be directly taken while in case of conflict the node starts a diff service on the editor
// the diff service shall show the data that has conflicts and the user can choose the best options
// every 15 seconds a heartbeat is sent to all the nodes to determine if all the nodes are still connected + to allow a consensus on the data that everyone has and the data with 2/3rd majority takes priority over the minority data are told to update the file as there changes has been rejected by the majority (fking majoritarian system fk yeah)


// how contentspace works
// the content space is a speceific location that holds all the version of the file inside the node
// every edit that is made is saved as the filename.ext.version in the contentspace
// the file is symlinked to the file in the contentspace upon every save
// the new version for the file is created in the contenspace and the symlink is update for the original file
// this file can only be saved if and only if there are no file names already there with the same version that is to be stored
// for instance if some other node that is running a version ahead already made a consesnsus and nodes edit were approved this can come and autosave as filename.ext.version on this node's contentspace
// before the file can now be symlinked onto the new version the issues must be fixed
// this opens the idea for a small commandment system for diff measurement
// a small c file, ./editor user_file_name.ext consensus.ext.version
// this diff editor can produce three output per line (addition, removal, modification)
// based on these three the user have to choose which one to take into consideration per line his change or the change from the node (only modifications are necessarily to be corrected, addition and deletion can be skipped over)
// after this ./editor proceed creates a new file version from the last known version in the contentspace and symlinks the new user_file_name.txt to the newly created version and a consensus is asked from all the networks
// a consensus works as the current version number is sent so that everyone can agree upon the same as a TCP request
// once the majority of people have decide a version as there latest and agreed on the consensus
// every node must update there consensus.ext.version by asking other nodes for the latest file versions allowing every other content to be updates as well
#include "weave/node.h"
#include "weave/ipc.h"
#include "weave/network.h"
#include "weave/workspace.h"

#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/poll.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

static volatile sig_atomic_t running = 1;

static void handle_sigint(int sig) {
    (void)sig;
    running = 0;
}

static int ipc_init(void) {
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) {
        perror("[fail] unix socket");
        return -1;
    }

    struct sockaddr_un addr = {0};
    addr.sun_family = AF_UNIX;
    get_ipc_sock_path(addr.sun_path, sizeof(addr.sun_path));

    unlink(addr.sun_path);

    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("[fail] unix bind");
        close(fd);
        return -1;
    }
    if (listen(fd, 5) < 0) {
        perror("[fail] unix listen");
        close(fd);
        return -1;
    }

    return fd;
}

static void handle_ipc(node_ctx_t *ctx, int ipc_fd) {
    int client_fd = accept(ipc_fd, NULL, NULL);
    if (client_fd < 0) return;

    char line[512];
    ssize_t n = read(client_fd, line, sizeof(line) - 1);
    if (n <= 0) {
        close(client_fd);
        return;
    }
    line[n] = '\0';
    line[strcspn(line, "\r\n")] = '\0';

    if (strcmp(line, "peers") == 0) {
        iptab_print(ctx, client_fd);
        dprintf(client_fd, "[ok] peers printed to daemon\n");
    } else if (strcmp(line, "discover") == 0) {
        broadcast(ctx, MSG_UDP_DISCOVER);
        dprintf(client_fd, "[ok] discover broadcast sent\n");
    } else if (strcmp(line, "status") == 0) {
        int local_ver = -1, cons_ver = -1;
        weave_state_read(&local_ver, &cons_ver);
        dprintf(client_fd, "node: %s (%s:%d)\n", ctx->id, ctx->local_ip, ctx->tcp_port);
        dprintf(client_fd, "version: local=%d consensus=%d\n", local_ver, cons_ver);
        dprintf(client_fd, "peers: %zu\n", ctx->peer_count);
        if (ctx->pending_merge) {
            dprintf(client_fd, "conflict: %s (run: weave merge %s)\n", ctx->pending_file, ctx->pending_file);
        }
    } else if (strncmp(line, "sync ", 5) == 0) {
        const char *file = line + 5;
        if (weave_propose_sync(ctx, file) == 0) {
            dprintf(client_fd, "[ok] sync proposed for %s\n", file);
        } else {
            dprintf(client_fd, "[fail] could not sync %s\n", file);
        }
    } else if (strncmp(line, "merged ", 7) == 0) {
        const char *file = line + 7;
        if (weave_notify_merged(ctx, file) == 0) {
            dprintf(client_fd, "[ok] submitted merge result for %s\n", file);
        } else {
            dprintf(client_fd, "[fail] no pending merge for %s\n", file);
        }
    } else if (strncmp(line, "send ", 5) == 0) {
        const char *msg = line + 5;
        broadcast_tcp_data(ctx, msg, (uint32_t)strlen(msg));
        dprintf(client_fd, "[ok] sent: %s\n", msg);
    } else if (strcmp(line, "quit") == 0) {
        dprintf(client_fd, "[ok] shutting down node '%s'\n", ctx->id);
        running = 0;
    } else if (line[0] != '\0') {
        dprintf(client_fd, "unknown ipc command: %s\n", line);
    }

    close(client_fd);
}

static int write_pid_file(pid_t pid) {
    FILE *fp = fopen(WEAVE_PID_FILE, "w");
    if (!fp) return - 1;
    fprintf(fp, "%ld\n", (long)pid);
    return (fclose(fp) == 0) ? 0 : -1;
}

int weave_daemon(int foreground, const char *node_id) {
    char root[1024];
    if (weave_ws_find_root(root, sizeof(root)) < 0 || chdir(root) < 0) {
        fprintf(stderr, "[fail] not a weave workspace (run 'weave init')\n");
        return 1;
    }
    signal(SIGPIPE, SIG_IGN);
    struct sigaction sa = {0};
    sa.sa_handler = handle_sigint;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    node_ctx_t ctx;
    if (node_init(&ctx, node_id) < 0) {
        return 1;
    }

    int ipc_fd = ipc_init();
    if (ipc_fd < 0) {
        node_cleanup(&ctx);
        return 1;
    }

    if (!foreground) {
        pid_t pid = fork();
        if (pid < 0) {
            perror("[fail] fork");
            close(ipc_fd);
            node_cleanup(&ctx);
            return 1;
        }
        if (pid > 0) {
            write_pid_file(pid);
            printf("[ok] weave daemon started in background (pid %ld)\n", (long)pid);
            return 0;
        }
        setsid();
        if (!freopen("/dev/null", "r", stdin) ||
            !freopen(WEAVE_LOG_FILE, "a", stdout) ||
            !freopen(WEAVE_LOG_FILE, "a", stderr)) {
            _exit(1);
        }
        setvbuf(stdout, NULL, _IOLBF, 0);
        setvbuf(stderr, NULL, _IOLBF, 0);
    } else {
        write_pid_file(getpid());
    }

    broadcast(&ctx, MSG_UDP_DISCOVER);
    time_t last_heartbeat = time(NULL);

    struct pollfd fds[3] = {
        { .fd = ctx.udp_fd, .events = POLLIN },
        { .fd = ctx.tcp_fd, .events = POLLIN },
        { .fd = ipc_fd, .events = POLLIN }
    };

    while (running) {
        int rc = poll(fds, 3, 1000);
        if (rc < 0) {
            if (errno == EINTR) continue;
            perror("[fail] poll");
            break;
        }

        if (fds[0].revents & POLLIN) udp_ext_receive(&ctx);
        if (fds[1].revents & POLLIN) tcp_ext_receive(&ctx);
        if (fds[2].revents & POLLIN) handle_ipc(&ctx, ipc_fd);

        tick_consensus(&ctx, 3);

        time_t now = time(NULL);
        if (difftime(now, last_heartbeat) >= HEARTBEAT_SEC) {
            broadcast(&ctx, MSG_UDP_HEARTBEAT);
            iptab_prune(&ctx, PEER_TIMEOUT_SEC);
            start_consensus(&ctx);
            last_heartbeat = now;
        }
    }

    close(ipc_fd);
    char sock_path[sizeof(((struct sockaddr_un *)0)->sun_path)];
    get_ipc_sock_path(sock_path, sizeof(sock_path));
    unlink(sock_path);
    remove(WEAVE_PID_FILE);
    printf("[ok] shutting down node '%s'\n", ctx.id);
    node_cleanup(&ctx);
    return 0;
}
