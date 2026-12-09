// the basic idea with the network.c is to not to ping a speceific network but to send multiple packets to the entire network on port 9999, this port is used by the nodes and any device having a node has this port open, since all the needed devices are in the same network this becomes way easier to do and connect, this function does these jobs
// heartbeat - it sends packet on the network to all the devices telling that there's a new node that want to join it
// heartbeat-rev - this does the job of responding to a heartbeat and by broadcasting that yes your heartbeat has been accepted and you are the part of the iptab now
// consensus - asks for consensus from the network on all the iptabs present (async function needs to wait until the consensus has been gathered)
// synchronize - this works to update the file data for the node by syncing to all other nodes, this is done per node and files may not be at the current state the user is writing
//
#include <asm-generic/socket.h>
#include <netinet/in.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>

#define UDP_PORT 9999

void get_local_ip(char *ip_buffer, size_t buffer_len) {
    int temp_sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (temp_sock < 0) {
        strncpy(ip_buffer, "127.0.0.1", buffer_len);
        return;
    }

    struct sockaddr_in remote_addr = {0};
    remote_addr.sin_family = AF_INET;
    remote_addr.sin_port = htons(53);
    inet_pton(AF_INET, "8.8.8.8", &remote_addr.sin_addr);

    if (connect(temp_sock, (struct sockaddr *)&remote_addr, sizeof(remote_addr)) == 0) {
        struct sockaddr_in local_addr = {0};
        socklen_t len = sizeof(local_addr);
        if (getsockname(temp_sock, (struct sockaddr *)&local_addr, &len) == 0) {
            inet_ntop(AF_INET, &local_addr.sin_addr, ip_buffer, buffer_len);
            close(temp_sock);
            return;
        }
    };

    close(temp_sock);
    strncpy(ip_buffer, "127.0.0.1", buffer_len);
}

int main() {
    // create an udp port at 9999 this will work as a broadcaster for hearbeat and basic low packet size operation such as consensus
    int udp_fd, tcp_fd;
    struct sockaddr_in udp_addr,tcp_addr;
    socklen_t tcp_len = sizeof(tcp_addr);

    if ((udp_fd = socket(AF_INET, SOCK_DGRAM, 0)) < 0) {
        printf("[fail] UDP connection failed");
        exit(EXIT_FAILURE);
    }

    int broadcast = 1;
    if (setsockopt(udp_fd, SOL_SOCKET, SO_BROADCAST, &broadcast, sizeof(broadcast)) < 0) {
        printf("[fail] setsockopt broadcast failed");
        close(udp_fd);
        exit(EXIT_FAILURE);
    }

    memset(&udp_addr, 0, sizeof(udp_addr));
    udp_addr.sin_family = AF_INET;
    udp_addr.sin_addr.s_addr = htonl(INADDR_ANY);
    udp_addr.sin_port = htons(UDP_PORT);

    if (bind(udp_fd, (const struct sockaddr *)&udp_addr, sizeof(udp_addr)) < 0) {
        printf("[fail] udp bind failed");
        close(udp_fd);
        exit(EXIT_FAILURE);
    }
    printf("[ok] udp socket bound at port %d\n", UDP_PORT);

    if ((tcp_fd = socket(AF_INET, SOCK_STREAM, 0)) < 0) {
        printf("[fail] tcp socket creation failed");
        close(udp_fd);
        exit(EXIT_FAILURE);
    }

    memset(&tcp_addr, 0, sizeof(tcp_addr));
    tcp_addr.sin_family = AF_INET;
    tcp_addr.sin_addr.s_addr = htonl(INADDR_ANY);
    tcp_addr.sin_port = htons(0); // assign a random available port
    
    if (bind(tcp_fd, (const struct sockaddr *)&tcp_addr, sizeof(tcp_addr)) < 0) {
        printf("[fail] tcp bind failed");
        close(udp_fd);
        close(tcp_fd);
        exit(EXIT_FAILURE);
    }

    if (getsockname(tcp_fd, (struct sockaddr*)&tcp_addr, &tcp_len) < 0) {
        printf("[fail] tcp get sockname failed");
        close(udp_fd);
        close(tcp_fd);
        exit(EXIT_FAILURE);
    }
    int assigned_tcp_port = ntohs(tcp_addr.sin_port);

    if (listen(tcp_fd, 10) < 0) {
        printf("[fail] tcp listen failed");
        close(udp_fd);
        close(tcp_fd);
        exit(EXIT_FAILURE);
    }

    char local_ip[INET_ADDRSTRLEN];
    get_local_ip(local_ip, sizeof(local_ip));
    printf("[ok] tcp server listening on %s:%d\n", local_ip, assigned_tcp_port);
    // socket now ready for recvfrom() and sendto() ops
    // can be closed later on using this line frees the port as well as the file descriptor to prevent memory leaks
    // close(sock_fd);
    //
    // create a small tcp connection on whatever port is available
    close(udp_fd);
    close(tcp_fd);
    return 0;
}
