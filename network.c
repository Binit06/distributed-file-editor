// the basic idea with the network.c is to not to ping a speceific network but to send multiple packets to the entire network on port 9999, this port is used by the nodes and any device having a node has this port open, since all the needed devices are in the same network this becomes way easier to do and connect, this function does these jobs
// heartbeat - it sends packet on the network to all the devices telling that there's a new node that want to join it
// heartbeat-rev - this does the job of responding to a heartbeat and by broadcasting that yes your heartbeat has been accepted and you are the part of the iptab now
// consensus - asks for consensus from the network on all the iptabs present (async function needs to wait until the consensus has been gathered)
// synchronize - this works to update the file data for the node by syncing to all other nodes, this is done per node and files may not be at the current state the user is writing
//
#include "network.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>

#define BCAST_IP "255.255.255.255"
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

int udp_ext_create_socket(uint16_t bind_port, int timeout_ms) {
    int sockfd = socket(AF_INET, SOCK_DGRAM, 0);
    if (sockfd < 0) return -1;

    int broadcast_enable = 1;
    if (setsockopt(sockfd, SOL_SOCKET, SO_BROADCAST, &broadcast_enable, sizeof(broadcast_enable)) < 0) {
        close(sockfd);
        return -1;
    }
    if (timeout_ms > 0) {
        struct timeval tv;
        tv.tv_sec = timeout_ms / 1000;
        tv.tv_usec = (timeout_ms % 1000) * 1000;
        setsockopt(sockfd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    }
    if (bind_port > 0) {
        struct sockaddr_in addr = {0};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_ANY);
        addr.sin_port = htons(bind_port);

        if (bind(sockfd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
            close(sockfd);
            return -1;
        }
    }
    return sockfd;
}

ssize_t udp_ext_broadcast(int sockfd, uint16_t dest_port, uint8_t msg_type, uint16_t seq_num, const void *data, uint16_t data_len) {
    if (data_len > MAX_PAYLOAD_LEN) return -1;
    udp_ext_packet_t pkt = {0};
    pkt.header.magic       = htonl(UDP_EXT_MAGIC);
    pkt.header.version     = UDP_EXT_VERSION;
    pkt.header.msg_type    = msg_type;
    pkt.header.seq_num     = htons(seq_num);
    pkt.header.payload_len = htons(data_len);

    if (data && data_len > 0) {
        memcpy(pkt.payload, data, data_len);
    }

    struct sockaddr_in bcast_addr = {0};
    bcast_addr.sin_family = AF_INET;
    bcast_addr.sin_port = htons(dest_port);
    bcast_addr.sin_addr.s_addr = htonl(INADDR_BROADCAST);

    size_t total_len = sizeof(udp_ext_header_t) + data_len;
    return sendto(sockfd, &pkt, total_len, 0, (struct sockaddr *)&bcast_addr, sizeof(bcast_addr));
}

ssize_t udp_ext_receive(int sockfd, udp_ext_packet_t *out_packet, struct sockaddr_in *sender_addr) {
    socklen_t addr_len = sizeof(struct sockaddr_in);
    ssize_t recv_len = recvfrom(sockfd, out_packet, sizeof(udp_ext_packet_t), 0, (struct sockaddr *)sender_addr, &addr_len);
    if (recv_len < (ssize_t)sizeof(udp_ext_header_t)) {
        return -1;
    }
    if (ntohl(out_packet->header.magic != UDP_EXT_MAGIC)) {
        return -2; // ignoring unrelated traffic
    }
    out_packet->header.seq_num = ntohs(out_packet->header.seq_num);
    out_packet->header.payload_len = ntohs(out_packet->header.payload_len);

    return out_packet->header.payload_len;
}

void broadcast(int sockfd, int tcp_port, int type) {
    // this consist of the action that is done when a broadcast occurs
    // a hearbeat is sent to the entire network
    // type = 1 -> heartbeat
    // type = 2 -> consensus
    struct sockaddr_in dest_addr;
    memset(&dest_addr, 0, sizeof(dest_addr));
    dest_addr.sin_family = AF_INET;
    dest_addr.sin_port = htons(UDP_PORT);
    inet_pton(AF_INET, BCAST_IP, &dest_addr.sin_addr);

    // since I am taking only one node per device I am free to take IP as the id of the node
    char local_ip[INET_ADDRSTRLEN];
    get_local_ip(local_ip, sizeof(local_ip));

    char msg[64];
    int len;
    if (type == 1) {
        len = snprintf(msg, sizeof(msg), "[heartbeat] %s %d", local_ip, tcp_port);
    } else if (type == 2) {
        len = snprintf(msg, sizeof(msg), "[consensus]");
    } else {
        printf("[fail]: only type = 1, heartbeat and type = 2, consensus are supported");
        return;
    }
    
    size_t sent;
    if (len > 0 && len < (int)sizeof(msg)) {
        sent = sendto(sockfd, msg, len, 0, (struct sockaddr*)&dest_addr, sizeof(dest_addr));
    }
    if (sent < 0) {
        printf("[fail]: faile to broadcast heartbear");
        // close(sockfd);
    }

    printf("[ok] heartbeat sent");
}

void recv_action(udp_ext_packet_t *out_packet) {
    // this consist of the action that is done when a broadcast occurs
    // this allows for the network to be able to perform the action of adding the new IP to the IPTab and updating the IPTab by calling a function inside the node hence allowing the node to discover each other clearly for future connections
    // there can be various actions here
    // sync -> this sends a small version number alongside sync that helps the network ignore the broadcase in case 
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
        exit(EXIT_FAILURE); }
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
