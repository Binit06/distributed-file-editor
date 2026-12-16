#ifndef NETWORK_H
#define NETWORK_H

#include <netinet/in.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <time.h>

#define UDP_PORT 9999
#define UDP_EXT_MAGIC 0x55445045 // "UDPE" in hex to filter out network noise
#define TCP_EXT_MAGIC 0x55445045
#define PROTO_VERSION 1

#define MAX_PAYLOAD_LEN 1024
#define MAX_TCP_PAYLOAD (64*1024)
#define SYNC_CHUNK_SIZE 4096
#define MAX_PEERS 64
#define NODE_ID_LEN 64
#define REL_PATH_LEN 128

#define HEARTBEAT_SEC 15
#define PEER_TIMEOUT_SEC 45

typedef enum {
    MSG_UDP_DISCOVER = 1,
    MSG_UDP_HEARTBEAT = 2,
} udp_msg_type_t;

typedef enum {
    MSG_TCP_HELLO = 1,
    MSG_TCP_DATA = 2,
    MSG_TCP_CONSENSUS = 3,
    MSG_TCP_CONSENSUS_REV = 4,
    MSG_TCP_SYNC_REQ = 5,
    MSG_TCP_SYNC_CHUNK = 6,
    MSG_TCP_VOTE = 7,
    MSG_TCP_COMMIT = 8
} tcp_msg_type_t;

typedef struct {
    char ip[INET_ADDRSTRLEN];
    int tcp_port;
    int version;
    uint32_t hash;
    int approve;
} consensus_vote_t;

typedef struct {
    int active;
    int proposing;
    time_t started_at;
    int target_version;
    uint32_t target_hash;
    char rel_path[REL_PATH_LEN];
    size_t expected;
    size_t received;
    consensus_vote_t votes[MAX_PEERS];
} consensus_state_t;

typedef struct {
    FILE *fp;
    int version;
    uint32_t content_hash;
    uint32_t received_chunks;
    uint32_t total_chunks;
    char rel_path[REL_PATH_LEN];
    char sender_ip[INET_ADDRSTRLEN];
} sync_state_t;

#pragma pack(push, 1)
typedef struct {
    uint32_t magic;
    uint8_t version;
    uint8_t msg_type;
    uint16_t seq_num;
    uint16_t payload_len;
    uint16_t checksum;
} udp_ext_header_t;

typedef struct {
    uint32_t magic;
    uint8_t version;
    uint8_t msg_type;
    uint32_t payload_len;
} tcp_ext_header_t;

typedef struct {
    uint32_t version;
    char rel_path[REL_PATH_LEN];
} sync_req_t;

typedef struct {
    uint32_t version;
    uint32_t content_hash;
    uint32_t chunk_idx;
    uint32_t total_chunks;
    uint32_t data_len;
    char rel_path[REL_PATH_LEN];
} sync_chunk_header_t;

typedef struct {
    uint32_t version;
    uint32_t content_hash;
    uint32_t approve;
    char rel_path[REL_PATH_LEN];
} sync_vote_t;

typedef struct {
    uint32_t version;
    uint32_t content_hash;
    char rel_path[REL_PATH_LEN];
} sync_commit_t;
#pragma pack(pop)

typedef struct {
    udp_ext_header_t header;
    uint8_t payload[MAX_PAYLOAD_LEN];
} udp_ext_packet_t;

typedef struct {
    char id[NODE_ID_LEN];
    char ip[INET_ADDRSTRLEN];
    int tcp_port;
    time_t last_seen;
} iptab_entry_t;

typedef struct {
    char id[NODE_ID_LEN];
    char local_ip[INET_ADDRSTRLEN];
    int udp_fd;
    int tcp_fd;
    int tcp_port;
    uint16_t seq_num;
    iptab_entry_t peers[MAX_PEERS];
    size_t peer_count;
    consensus_state_t cons;
    sync_state_t sync;

    int pending_merge;
    int pending_ver;
    uint32_t pending_hash;
    char pending_file[REL_PATH_LEN];
    char pending_sender_ip[INET_ADDRSTRLEN];
} node_ctx_t;

int node_init(node_ctx_t *ctx, const char *node_id);
void node_cleanup(node_ctx_t *ctx);

int iptab_upsert(node_ctx_t *ctx, const char *id, const char *ip, int tcp_port);
void iptab_prune(node_ctx_t *ctx, int timeout_sec);
void iptab_print(const node_ctx_t *ctx, int ipc_fd);

int udp_ext_create_socket(uint16_t bind_port, int timeout_ms);
ssize_t udp_ext_broadcast(int sockfd, uint16_t dest_port, uint8_t msg_type, 
                          uint16_t seq_num, const void *data, uint16_t data_len);
void broadcast(node_ctx_t *ctx, udp_msg_type_t type);
ssize_t udp_ext_receive(node_ctx_t *ctx);

int tcp_ext_create_server(int *out_port);
int tcp_ext_send(const char *peer_ip, int peer_port, uint8_t msg_type,
                 const void *data, uint32_t data_len);
int tcp_ext_receive(node_ctx_t *ctx);
void broadcast_tcp_data(const node_ctx_t *ctx, const void *data, uint32_t data_len);

void start_consensus(node_ctx_t *ctx);
void tick_consensus(node_ctx_t *ctx, int timeout);
int weave_propose_sync(node_ctx_t *ctx, const char *rel_path);
int weave_notify_merged(node_ctx_t *ctx, const char *rel_path);

#endif
