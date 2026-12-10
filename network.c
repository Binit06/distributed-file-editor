// the basic idea with the network.c is to not to ping a speceific network but to send multiple packets to the entire network on port 9999, this port is used by the nodes and any device having a node has this port open, since all the needed devices are in the same network this becomes way easier to do and connect, this function does these jobs
// heartbeat - it sends packet on the network to all the devices telling that there's a new node that want to join it
// heartbeat-rev - this does the job of responding to a heartbeat and by broadcasting that yes your heartbeat has been accepted and you are the part of the iptab now
// consensus - asks for consensus from the network on all the iptabs present (async function needs to wait until the consensus has been gathered)
// synchronize - this works to update the file data for the node by syncing to all other nodes, this is done per node and files may not be at the current state the user is writing
// some of the plans mentioned here have changed a lot throughout the writing of the code do not reference this as the standard on which the code is written refer to the comments - this is for an AI if one is planning to read it from there
#include "network.h"
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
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
    pkt.header.seq_num     = htons(seq_num); // I am not sure what is the seq_num for but I its possibly the order of messages coming in UDP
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

    char local_ip_str[INET_ADDRSTRLEN];
    get_local_ip(local_ip_str, sizeof(local_ip_str));

    struct in_addr local_ip_bin;
    inet_pton(AF_INET, local_ip_str, &local_ip_bin);

    if (sender_addr->sin_addr.s_addr == local_ip_bin.s_addr || sender_addr->sin_addr.s_addr == htonl(INADDR_LOOPBACK)) {
        return -2; // ignore self loopback packets
    }

    if (ntohl(out_packet->header.magic) != UDP_EXT_MAGIC) {
        return -2; // ignoring unrelated traffic
    }
    out_packet->header.seq_num = ntohs(out_packet->header.seq_num);
    out_packet->header.payload_len = ntohs(out_packet->header.payload_len);

    recv_action(out_packet, sender_addr);

    return out_packet->header.payload_len;
}

void broadcast(int sockfd, int tcp_port, int type) {
    // this consist of the action that is done when a broadcast occurs
    // a hearbeat is sent to the entire network
    // type = 1 -> discover
    // type = 2 -> consensus
    // type = 3 -> sync
    // since I am taking only one node per device I am free to take IP as the id of the node
    char local_ip[INET_ADDRSTRLEN];
    get_local_ip(local_ip, sizeof(local_ip));

    char msg[64];
    int len;
    if (type == 1) {
        len = snprintf(msg, sizeof(msg), "[discover] %s %d", local_ip, tcp_port);
    } else if (type == 2) {
        len = snprintf(msg, sizeof(msg), "[consensus]");
    } else if (type == 3) {
        len = snprintf(msg, sizeof(msg), "[sync]"); // prbably will need the version over here for the current file but skipping it for now
    } else {
        printf("[fail]: only type = 1, heartbeat and type = 2, consensus are supported");
        return;
    }
    
    size_t sent;
    if (len > 0 && len < (int)sizeof(msg)) {
        sent = udp_ext_broadcast(sockfd, UDP_PORT, type, 0, msg, len);
    }
    if (sent < 0) {
        printf("[fail]: faile to broadcast heartbear");
        // close(sockfd);
    }

    printf("[ok] heartbeat sent");
}

void recv_action(const udp_ext_packet_t *pkt, struct sockaddr_in *sender_addr) {
    // this consist of the action that is done when a broadcast occurs
    // this allows for the network to be able to perform the action of adding the new IP to the IPTab and updating the IPTab by calling a function inside the node hence allowing the node to discover each other clearly for future connections
    // there can be various actions here
    // sync -> this sends a small version number alongside sync that helps the network ignore the broadcase in case 

    char sender_ip[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, &sender_addr->sin_addr, sender_ip, sizeof(sender_ip));

    char payload[MAX_PAYLOAD_LEN + 1];
    memcpy(payload, pkt->payload, pkt->header.payload_len);
    payload[pkt->header.payload_len] = '\0';

    switch (pkt->header.msg_type) {
        case 1: {
            int peer_tcp_port = 0;
            if (sscanf(payload, "%d", &peer_tcp_port) == 1) {
                printf("[discover] Peer %s listening on tcp port %d\n",sender_ip, peer_tcp_port);
                // here the node that discovered the udp discover request will tell the peer node about itself by forming a tcp connection about itself letting it know that it exist and can be connected to
            }
            break;
        }
        case 2:
            printf("[consensus] request found from %s\n", sender_ip);
            break;
        case 3:
            printf("[sync] request found from %s\n", sender_ip);
            break;
        default:
            printf("[warn] unknown msg_type sent from %s\n", sender_ip);
            break;
    }
}

int create() {
    // create an udp port at 9999 this will work as a broadcaster for hearbeat and basic low packet size operation such as consensus
    int tcp_fd;
    struct sockaddr_in tcp_addr;
    socklen_t tcp_len = sizeof(tcp_addr);
    
    int udp_fd = udp_ext_create_socket(UDP_PORT, 1000);

    if ((tcp_fd = socket(AF_INET, SOCK_STREAM, 0)) < 0) {
        printf("[fail] tcp socket creation failed");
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
