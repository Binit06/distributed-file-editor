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
// do not take this into consideration, the plan has changed a lot and read the comments on the functions to get an idea of how things work

#include "network.h"

#include <errno.h>                                                                                                                                                                      
#include <poll.h>                                                                                                                                                                       
#include <signal.h>                                                                                                                                                                     
#include <stdio.h>                                                                                                                                                                      
#include <string.h>                                                                                                                                                                     
#include <sys/poll.h>
#include <time.h>
#include <unistd.h> 

static volatile sig_atomic_t running = 1;
static void handle_sigint(int sig) {
    (void)sig;
    running = 0;
}

static void handle_stdin(node_ctx_t *ctx, struct pollfd *stdin_pfd) {                                                                                                                   
    char line[512];                                                                                                                                                                     
    if (!fgets(line, sizeof(line), stdin)) {                                                                                                                                            
        stdin_pfd->fd = -1; /* EOF: stop polling stdin */                                                                                                                               
        return;                                                                                                                                                                         
    }                                                                                                                                                                                   
    line[strcspn(line, "\r\n")] = '\0';                                                                                                                                                 
                                                                                                                                                                                        
    if (strcmp(line, "peers") == 0) {                                                                                                                                                   
        iptab_print(ctx);                                                                                                                                                               
    } else if (strcmp(line, "discover") == 0) {                                                                                                                                         
        broadcast(ctx, MSG_UDP_DISCOVER);                                                                                                                                               
    } else if (strncmp(line, "send ", 5) == 0) {                                                                                                                                        
        const char *msg = line + 5;                                                                                                                                                     
        broadcast_tcp_data(ctx, msg, (uint32_t)strlen(msg));                                                                                                                            
    } else if (strcmp(line, "quit") == 0) {                                                                                                                                             
        running = 0;                                                                                                                                                                    
    } else if (line[0] != '\0') {                                                                                                                                                       
        printf("Commands: peers | discover | send <text> | quit\n");                                                                                                                    
    }                                                                                                                                                                                   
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

    broadcast(&ctx, MSG_UDP_DISCOVER);
    time_t last_hearbeat = time(NULL);

    struct pollfd fds[3] = {
        { .fd = ctx.udp_fd, .events = POLLIN },
        { .fd = ctx.tcp_fd, .events = POLLIN },
        { .fd = STDIN_FILENO, .events = POLLIN },
    };

    while (running) {
        int rc = poll(fds, 3, 1000);
        if (rc < 0) {
            if (errno == EINTR) continue;
            perror("[fail] poll");
            break;
        }

        if (fds[0].revents & POLLIN) {
            udp_ext_receive(&ctx);
        }
        if (fds[1].revents & POLLIN) {
            tcp_ext_receive(&ctx);
        }
        if (fds[2].fd >= 0 && (fds[2].revents & (POLLIN | POLLHUP))) {
            handle_stdin(&ctx, &fds[2]);
        }

        time_t now = time(NULL);
        if (difftime(now, last_hearbeat) >= HEARTBEAT_SEC) {
            broadcast(&ctx, MSG_UDP_HEARTBEAT);
            iptab_prune(&ctx, PEER_TIMEOUT_SEC);
            last_hearbeat = now;
        }
    }

    printf("\n[ok] shutting down node '%s' \n", ctx.id);
    node_cleanup(&ctx);
    return 0;
};
