// every udp has an inbuilt function that receives and sends the request
// this header will extend the function to handle handshake and calling a discovery function whose implementation will be done in network.c
//
#ifndef NETWORK_H
#define NETWORK_H

#include <netinet/in.h>

#define UDP_EXT_MAGIC   0x55445045 // "UDPE" in hex to filter out random network noise
#define UDP_EXT_VERSION 1
#define MAX_PAYLOAD_LEN 1024

typedef enum {
    MSG_DISCOVER = 1,
    MSG_RESPONSE = 2,
    MSG_DATA = 3
} udp_msg_type_t;

#pragma pack(push, 1)
typedef struct {
    uint32_t magic;       // Magic number to validate packet
    uint8_t  version;     // Protocol version
    uint8_t  msg_type;    // Type of message (udp_msg_type_t)
    uint16_t seq_num;     // Sequence number for tracking/deduplication
    uint16_t payload_len; // Length of the following data
    uint16_t checksum;    // Optional integrity check
} udp_ext_header_t;
#pragma pack(pop)

typedef struct {
    udp_ext_header_t header;
    uint8_t payload[MAX_PAYLOAD_LEN];
} udp_ext_packet_t;

// create the udp socket configured with SO_BROADCAST
int udp_ext_create_socket(uint16_t bind_port, int timeout_ms);

// broadcast the message
ssize_t udp_ext_broadcast(int sockfd, uint16_t dest_port, uint8_t msg_type, uint16_t seq_num, const void *data, uint16_t data_len);

// receive a packet, validate custom header, extract payload
ssize_t udp_ext_receive(int sockfd, udp_ext_packet_t *out_packet, struct sockaddr_in *sender_addr);

// action defined by the user that occurs with broadcast and receive
void broadcast(int sockfd, int tcp_port, int type);
void recv_action(const udp_ext_packet_t *pkt, struct sockaddr_in *sender_addr);
#endif
