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
#include "ipc.h"
#include "network.h"

#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/poll.h>
#include <sys/socket.h>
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
    } else if (strncmp(line, "send ", 5) == 0) {
        const char *msg = line + 5;
        broadcast_tcp_data(ctx, msg, (uint32_t)strlen(msg));
        dprintf(client_fd, "[ok] snet: %s\n", msg);
    } else if (strcmp(line, "quit") == 0) {
        dprintf(client_fd, "[ok] shutting down node '%s'\n", ctx->id);
        running = 0;
    } else if (line[0] != '\0') {
        dprintf(client_fd, "Commands: peers | discover | send <text> | quit\n");
    }

    close(client_fd);
}

int main(int argc, char **argv) {
    // the node calls upon the network to first discover every node that is there in this subnet
    // once the connection is established a discover request is sent from the node to tell all the other nodes that someone is there open the gates
    // automatically the network has a recv action that when sees a udp request make a tcp call to the network to see if it is still there
    // if so the node is added to the iptab
    // the same happens on the other node as well when the connect request succeeds it also adds the sender ip to the ip tab
    // now all of the nodes that responded to the discover know each other and can talk to each other
    signal(SIGPIPE, SIG_IGN);
    struct sigaction sa = {0};
    sa.sa_handler = handle_sigint;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    node_ctx_t ctx;
    const char *custom_id = (argc > 1) ? argv[1] : NULL;
    if (node_init(&ctx, custom_id) < 0) {
        return 1;
    }

    int ipc_fd = ipc_init();
    if (ipc_fd < 0) {
        node_cleanup(&ctx);
        return 1;
    }

    broadcast(&ctx, MSG_UDP_DISCOVER);
    time_t last_hearbeat = time(NULL);

    struct pollfd fds[3] = {
        { .fd = ctx.udp_fd, .events = POLLIN },
        { .fd = ctx.tcp_fd, .events = POLLIN },
        { .fd = ipc_fd, .events = POLLIN },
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
        if (difftime(now, last_hearbeat) >= HEARTBEAT_SEC) {
            broadcast(&ctx, MSG_UDP_HEARTBEAT);
            iptab_prune(&ctx, PEER_TIMEOUT_SEC);
            last_hearbeat = now;
        }
    }
    
    close(ipc_fd);
    char sock_path[sizeof(((struct sockaddr_un *)0)->sun_path)];
    get_ipc_sock_path(sock_path, sizeof(sock_path));
    unlink(sock_path);
    printf("\n[ok] shutting down node '%s' \n", ctx.id);
    node_cleanup(&ctx);
    return 0;
};
