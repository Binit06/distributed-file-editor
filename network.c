// the basic idea with the network.c is to not to ping a speceific network but to send multiple packets to the entire network on port 9999, this port is used by the nodes and any device having a node has this port open, since all the needed devices are in the same network this becomes way easier to do and connect, this function does these jobs
// heartbeat - it sends packet on the network to all the devices telling that there's a new node that want to join it
// heartbeat-rev - this does the job of responding to a heartbeat and by broadcasting that yes your heartbeat has been accepted and you are the part of the iptab now
// consensus - asks for consensus from the network on all the iptabs present (async function needs to wait until the consensus has been gathered)
// synchronize - this works to update the file data for the node by syncing to all other nodes, this is done per node and files may not be at the current state the user is writing
// some of the plans mentioned here have changed a lot throughout the writing of the code do not reference this as the standard on which the code is written refer to the comments - this is for an AI if one is planning to read it from there
#include "network.h"
#include "merge.h"

#include <netinet/in.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
#include <arpa/inet.h>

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
    snprintf(ip_buffer, buffer_len, "127.0.0.1");
}

static ssize_t send_all(int sock_fd, const void *buf, size_t len) {
    size_t total = 0;
    const uint8_t *p = buf;
    while (total < len) {
        ssize_t n = send(sock_fd, p + total, len - total, 0);
        if (n <= 0) {
            if (n < 0 && errno == EINTR) continue;
            return -1;
        }
        total += (size_t)n;
    }
    return (ssize_t)total;
}

static ssize_t recv_all(int sock_fd, void *buf, size_t len) {
    size_t total = 0;
    uint8_t *p = buf;
    while (total < len) {
        ssize_t n = recv(sock_fd, p + total, len - total, 0);
        if (n <= 0) {
            if (n < 0 && errno == EINTR) continue;
            return -1;
        }
        total += (size_t)n;
    }
    return total;
}

int iptab_upsert(node_ctx_t *ctx, const char *id, const char *ip, int tcp_port) {
    if (!ctx || !id || !ip || tcp_port <= 0) return -1;
    if (strcmp(id, ctx->id) == 0) return 0;
    time_t now = time(NULL);
    for (size_t i = 0; i < ctx->peer_count; i++) {
        if (strcmp(ctx->peers[i].id, id) == 0) {
            snprintf(ctx->peers[i].ip, sizeof(ctx->peers[i].ip), "%s", ip);
            ctx->peers[i].tcp_port = tcp_port;
            ctx->peers[i].last_seen = now;
            return 0;
        }
    }

    if (ctx->peer_count >= MAX_PEERS) {
        fprintf(stderr, "[warn] iptab full, cannot add %s\n", id);
        return -1;
    }

    iptab_entry_t *entry = &ctx->peers[ctx->peer_count++];
    snprintf(entry->id, sizeof(entry->id), "%s", id);
    snprintf(entry->ip, sizeof(entry->ip), "%s", ip);
    entry->tcp_port = tcp_port;
    entry->last_seen = now;

    printf("[iptab] + added peer %s (%s:%d)\n", entry->id, entry->ip, entry->tcp_port);
    return 1;
}

void iptab_prune(node_ctx_t *ctx, int timeout_sec) {
    time_t now = time(NULL);
    size_t i = 0;
    while (i < ctx->peer_count) {
        if (difftime(now, ctx->peers[i].last_seen) > timeout_sec) {
            printf("[iptab] - pruned stale peer %s (%s:%d)\n", ctx->peers[i].id, ctx->peers[i].ip, ctx->peers[i].tcp_port);
            ctx->peers[i] = ctx->peers[ctx->peer_count - 1];
            ctx->peer_count--;
        } else {
            i++;
        }
    }
}

void iptab_print(const node_ctx_t *ctx, int ipc_fd) {
    time_t now = time(NULL);
    dprintf(ipc_fd,"%zu peers\n", ctx->peer_count);
    for (size_t i = 0; i < ctx->peer_count; i++) {
        dprintf(ipc_fd,"[%zu] id=%s ip=%s, port=%d, last_seen=%.0fs ago\n", i, ctx->peers[i].id, ctx->peers[i].ip, ctx->peers[i].tcp_port, difftime(now, ctx->peers[i].last_seen));
    }
}

int udp_ext_create_socket(uint16_t bind_port, int timeout_ms) {
    int sockfd = socket(AF_INET, SOCK_DGRAM, 0);
    if (sockfd < 0) return -1;

    int yes = 1;
    if (setsockopt(sockfd, SOL_SOCKET, SO_BROADCAST, &yes, sizeof(yes)) < 0) {
        close(sockfd);
        return -1;
    }
    if (timeout_ms > 0) {
        struct timeval tv = {
            .tv_sec = timeout_ms / 1000,
            .tv_usec = (timeout_ms % 1000) * 1000
        };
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
    udp_ext_packet_t pkt   = {0};
    pkt.header.magic       = htonl(UDP_EXT_MAGIC);
    pkt.header.version     = PROTO_VERSION;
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

void broadcast(node_ctx_t *ctx, udp_msg_type_t type) {
    char msg[128];
    int len = snprintf(msg, sizeof(msg), "%s %d", ctx->id, ctx->tcp_port);
    if (len <= 0 || len >= (int)sizeof(msg)) {
        fprintf(stderr, "[fail] failed to send udp payload\n");
        return;
    }
    ssize_t sent = udp_ext_broadcast(ctx->udp_fd, UDP_PORT, (uint8_t)type, ctx->seq_num++, msg, (uint16_t)len);
    if (sent < 0) {
        perror("[fail] udp broadcast");
    } else {
        printf("[ok] udp broadcast type=%d (%zd bytes)\n", type, sent);
    }
}

static void send_tcp_hello(const node_ctx_t *ctx, const char *peer_ip, int peer_port) {
    char hello[128];
    int len = snprintf(hello, sizeof(hello), "%s %d", ctx->id, ctx->tcp_port);
    if (len > 0 && len < (int)sizeof(hello)) {
        if (tcp_ext_send(peer_ip, peer_port, MSG_TCP_HELLO, hello, (uint32_t)len) < 0) {
            fprintf(stderr, "[warn] failed tcp hello to %s:%d\n", peer_ip, peer_port);
        }
    }
}

ssize_t udp_ext_receive(node_ctx_t *ctx) {
    udp_ext_packet_t pkt;
    struct sockaddr_in sender_addr = {0};
    socklen_t addr_len = sizeof(sender_addr);

    ssize_t recv_len = recvfrom(ctx->udp_fd, &pkt, sizeof(pkt), 0, (struct sockaddr *)&sender_addr, &addr_len);
    if (recv_len < (ssize_t)sizeof(udp_ext_header_t)) {
        return -1;
    }
    if (ntohl(pkt.header.magic) != UDP_EXT_MAGIC || pkt.header.version != PROTO_VERSION) {
        return -2;
    }

    uint16_t payload_len = ntohs(pkt.header.payload_len);
    if (payload_len > MAX_PAYLOAD_LEN || recv_len < (ssize_t)(sizeof(udp_ext_header_t) + payload_len)) {
        return -2;
    }
    char sender_ip[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, &sender_addr.sin_addr, sender_ip, sizeof(sender_ip));

    char payload[MAX_PAYLOAD_LEN + 1];
    memcpy(payload, pkt.payload, payload_len);
    payload[payload_len] = '\0';

    char peer_id[NODE_ID_LEN];
    int peer_tcp_port = 0;
    if (sscanf(payload, "%63s %d", peer_id, &peer_tcp_port) != 2) {
        fprintf(stderr, "[warn] malformed udp payload from %s: %s\n", sender_ip, payload);
        return -2;
    }

    if (strcmp(peer_id, ctx->id) == 0) {
        return -2; // ignoring self broadcast
    }

    int added = iptab_upsert(ctx, peer_id, sender_ip, peer_tcp_port);
    switch (pkt.header.msg_type) {
        case MSG_UDP_DISCOVER:
            printf("[udp-discover] %s at %s:%d\n", peer_id, sender_ip, peer_tcp_port);
            send_tcp_hello(ctx, sender_ip, peer_tcp_port);
            break;
        case MSG_UDP_HEARTBEAT:
            if (added == 1) {
                /* newly noticed peer via heartbeat: introduce ourselves */
                send_tcp_hello(ctx, sender_ip, peer_tcp_port);
            }
            break;
        default:
            printf("[warn] unknown udp msg_type %u from %s\n", pkt.header.msg_type, sender_ip);
            break;
    }
    return payload_len;
}

int tcp_ext_create_server(int *out_port) {
    int tcp_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (tcp_fd < 0) return -1;

    int yes = 1;
    setsockopt(tcp_fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    struct sockaddr_in tcp_addr = {0};
    tcp_addr.sin_family = AF_INET;
    tcp_addr.sin_addr.s_addr = htonl(INADDR_ANY);
    tcp_addr.sin_port = htons(0);

    if (bind(tcp_fd, (struct sockaddr *)&tcp_addr, sizeof(tcp_addr)) < 0) {
        close(tcp_fd);
        return -1;
    }

    socklen_t tcp_len = sizeof(tcp_addr);
    if (getsockname(tcp_fd, (struct sockaddr *)&tcp_addr, &tcp_len) < 0) {
        close(tcp_fd);
        return -1;
    }
    *out_port = ntohs(tcp_addr.sin_port);
    if (listen(tcp_fd, 16) < 0) {
        close(tcp_fd);
        return -1;
    }
    return tcp_fd;
}

int tcp_ext_send(const char *peer_ip, int peer_port, uint8_t msg_type, const void *data, uint32_t data_len) {
    if (data_len > MAX_TCP_PAYLOAD) return -1;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    struct timeval tv = {
        .tv_sec = 3,
        .tv_usec = 0
    };
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    struct sockaddr_in addr = {0};
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)peer_port);
    if (inet_pton(AF_INET, peer_ip, &addr.sin_addr) <= 0) {
        close(fd);
        return -1;
    }

    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        close(fd);
        return -1;
    }

    tcp_ext_header_t hdr = {
        .magic = htonl(TCP_EXT_MAGIC),
        .version = PROTO_VERSION,
        .msg_type = msg_type,
        .payload_len = htonl(data_len)
    };

    if (send_all(fd, &hdr, sizeof(hdr)) < 0 || (data_len > 0 && send_all(fd, data, data_len) < 0)) {
        close(fd);
        return -1;
    }

    close(fd);
    return 0;
}

static void tcp_recv_action(node_ctx_t *ctx, const char *sender_ip, uint8_t msg_type, const uint8_t *payload, uint32_t payload_len) {
    switch (msg_type) {
        case MSG_TCP_HELLO: {
            char peer_id[NODE_ID_LEN];
            int peer_tcp_port = 0;
            if (payload && sscanf((const char *)payload, "%63s %d", peer_id, &peer_tcp_port) == 2) {
                printf("[tcp-hello] %s at %s:%d\n", peer_id, sender_ip, peer_tcp_port);
                iptab_upsert(ctx, peer_id, sender_ip, peer_tcp_port);
            }
            break;
        }
        case MSG_TCP_DATA:
            printf("[tcp-data] %u bytes from %s: %.*s\n", payload_len, sender_ip, (int)payload_len, payload ? (const char *)payload : "");
            break;
        case MSG_TCP_CONSENSUS: {
            printf("[tcp-consensus] from %s (%u bytes)\n", sender_ip, payload_len);
            int v = -1;
            get_consensus(&v);
            if (v == -1) {
                printf("[fail] node does not know correct versions");
                return;
            }
            for (size_t i = 0; i < ctx->peer_count; i++) {
                if (strcmp(ctx->peers[i].ip, sender_ip) == 0) {
                    tcp_ext_send(
                        ctx->peers[i].ip, 
                        ctx->peers[i].tcp_port, 
                        MSG_TCP_CONSENSUS_REV, 
                        &v, 
                        sizeof(v)
                    );
                }
            }
            printf("[tcp-consensus-sent] to %s [%d] as consensus version\n", sender_ip, v);
            break;
        }
        case MSG_TCP_CONSENSUS_REV:
            if (!ctx->cons.active || !payload || payload_len < sizeof(int)) break;

            int peer_ver = 0;
            memcpy(&peer_ver, payload, sizeof(int));
            for (size_t i = 0; i< ctx->cons.received; i++) {
                if (strcmp(ctx->cons.votes[i].ip, sender_ip) == 0) return;
            }

            if (ctx->cons.received < MAX_PEERS) {
                consensus_vote_t *vote = &ctx->cons.votes[ctx->cons.received++];
                snprintf(vote->ip, sizeof(vote->ip), "%s", sender_ip);
                vote->version = peer_ver;

                for (size_t i = 0; i < ctx->peer_count; i++) {
                    if (strcmp(ctx->peers[i].ip, sender_ip) == 0) {
                        vote->tcp_port = ctx->peers[i].tcp_port;
                        break;
                    }
                }
            }
            printf("[tcp-concensus-rev] %s voted %d", sender_ip, peer_ver);
            if (ctx->cons.received >= ctx->cons.expected) {
                finish_consensus(ctx);
            }
            break;
        case MSG_TCP_SYNC_CHUNK: {
            if (payload && payload_len == sizeof(int)) {
                int req_ver = 0;
                memcpy(&req_ver, payload, sizeof(int));
                int my_ver = -1;
                get_consensus(&my_ver);
                int peer_port = lookup_peer_port(ctx, sender_ip);
                if (my_ver >= req_ver && peer_port > 0) {
                    send_file_chunks(sender_ip, peer_port, "data.txt", my_ver);
                }
            } else {
                handle_sync_chunk(ctx, sender_ip, payload, payload_len);
            }
            break;
        }
        default:
            printf("[warn] unknown tcp msg_type %u from %s\n", msg_type, sender_ip);
            break;
    }
}

void start_consensus(node_ctx_t *ctx) {
    if (ctx->peer_count == 0) return;
    memset(&ctx->cons, 0, sizeof(ctx->cons));
    ctx->cons.active = 1;
    ctx->cons.started_at = time(NULL);

    for (size_t i = 0; i < ctx->peer_count; i++) {
        if (tcp_ext_send(ctx->peers[i].ip, ctx->peers[i].tcp_port, MSG_TCP_CONSENSUS, NULL, 0) == 0) {
            ctx->cons.expected++;
        }
    }

    if (ctx->cons.expected == 0) {
        ctx->cons.active = 0;
    }
}

void get_consensus(int *v) {
    // its not important to care on what the entire networks consensus is what's important is what the peers think, those peers decision might change with the entire network later on and hence similaraly at the end everyone can get the correct document
    FILE *ver = fopen("version.txt", "r");
    if (ver == NULL) {
        perror("[fail] no version file found the node is out of track");
        return;
    }

    char line[32];
    if (fgets(line, sizeof(line), ver) != NULL) {
        char *space = strchr(line, ' ');
        if (space != NULL) {
            *v = atoi(space + 1);
        } else {
            *v = -1;
        }
        printf("first line: %s\n", line);
    } else {
        printf("not able to read the first line");
    }

    fclose(ver);
    return;
}

void finish_consensus(node_ctx_t *ctx) {
    ctx->cons.active = 0;
    if (ctx->cons.received == 0) return;

    int my_ver = -1;
    get_consensus(&my_ver);
    int best_ver = my_ver;
    const consensus_vote_t *best_peer = NULL;

    for (size_t i = 0; i < ctx->cons.received; i++) {
        if (ctx->cons.votes[i].version > best_ver) {
            best_ver = ctx->cons.votes[i].version;
            best_peer = &ctx->cons.votes[i];
        }
    }

    if (best_peer) {
        printf("[consensus] behind (mine=%d, best=%d, from %s:%d)", my_ver, best_ver, best_peer->ip, best_peer->tcp_port);
        tcp_ext_send(best_peer->ip, best_peer->tcp_port, MSG_TCP_SYNC_CHUNK, &best_ver, sizeof(int));
    } else {
        printf("[consensus] up to date at v%d\n", my_ver);
    }
}

void tick_consensus(node_ctx_t *ctx, int timeout) {
    if (ctx->cons.active && difftime(time(NULL), ctx->cons.started_at) > timeout) {
        printf("[timeout] time out for taking consensus");
        finish_consensus(ctx);
    }
}

int lookup_peer_port(const node_ctx_t *ctx, const char *ip) {
    for (size_t i = 0; i < ctx->peer_count; i++) {
        if (strcmp(ctx->peers[i].ip, ip) == 0) {
            return ctx->peers[i].tcp_port;
        }
    }
    return -1;
}

static int update_consensus_version(const char *path, int new_consensus_ver) {
    FILE *vf = fopen(path, "r");
    int local_ver = 0;

    if (vf) {
        char first[64];
        if (fgets(first, sizeof(first), vf)) {
            sscanf(first, "%d", &local_ver);
        }
        fclose(vf);
    }
    vf = fopen(path, "w");
    if (!vf) return -1;
    fprintf(vf, "%d %d\n", local_ver, new_consensus_ver);
    fclose(vf);
    return 0;
}

void send_file_chunks(const char *peer_ip, int peer_port, const char *file_path, int version) {
    FILE *fp = fopen(file_path, "rb");
    if (!fp) {
        perror("[sync] failed to open file for reading");
        return;
    }

    fseek(fp, 0, SEEK_END);
    long fs = ftell(fp);
    rewind(fp);
    
    uint32_t total_chunks = (fs == 0) ? 1 : (uint32_t)((fs + SYNC_CHUNK_SIZE - 1) / SYNC_CHUNK_SIZE);
    uint8_t buf[sizeof(sync_chunk_header_t) + SYNC_CHUNK_SIZE];
    uint32_t chunk_idx = 0;

    while (chunk_idx < total_chunks) {
        size_t n = fread(buf + sizeof(sync_chunk_header_t), 1, SYNC_CHUNK_SIZE, fp);
        sync_chunk_header_t hdr = {
            .version = htonl((uint32_t)version),
            .chunk_idx = htonl(chunk_idx),
            .total_chunks = htonl(total_chunks),
            .data_len = htonl((uint32_t)n)
        };

        memcpy(buf, &hdr, sizeof(hdr));
        uint32_t pkt_len = (uint32_t)(sizeof(hdr) + n);
        if (tcp_ext_send(peer_ip, peer_port, MSG_TCP_SYNC_CHUNK, buf, pkt_len) < 0) {
            fprintf(stderr, "[sync] failed sending chunk %u/%u\n", chunk_idx, total_chunks);
            break;
        }
        chunk_idx++;
    }
    fclose(fp);
    printf("[sync] sent %u chunks (v%d) to %s:%d\n", chunk_idx, version, peer_ip, peer_port);
}


void handle_sync_chunk(node_ctx_t *ctx, const char *sender_ip, const uint8_t *payload, uint32_t payload_len) {
    if (!payload || payload_len < sizeof(sync_chunk_header_t)) return;
    const char *spath = "sync.tmp";
    const char *opath = "data.txt";
    const char *vpath = "version.txt";

    sync_chunk_header_t hdr;
    memcpy(&hdr, payload, sizeof(hdr));

    int version = (int)ntohl(hdr.version);
    uint32_t chunk_idx = ntohl(hdr.chunk_idx);
    uint32_t total_chunks = ntohl(hdr.total_chunks);
    uint32_t data_len = ntohl(hdr.data_len);

    if (sizeof(hdr) + data_len > payload_len) return;

    int my_ver = -1;
    get_consensus(&my_ver);
    int sender_port = lookup_peer_port(ctx, sender_ip);

    if (my_ver != -1) {
        if (version == my_ver) {
            // base condition for stopping ping pong
            return;
        }
        if (version < my_ver) {
            // older version reject the changed not required mf
            // take my new version you oldy
            if (chunk_idx == 0 && sender_port > 0) {
                send_file_chunks(sender_ip, sender_port, opath, my_ver);
            }
            return;
        }
    }

    if (chunk_idx == 0) {
        if (ctx->sync.fp) fclose(ctx->sync.fp);
        ctx->sync.fp = fopen("sync.tmp", "wb");
        if (!ctx->sync.fp) {
            perror("[sync] failed to open temp files");
            return;
        }
        ctx->sync.version = version;
        ctx->sync.received_chunks = 0;
        ctx->sync.total_chunks = total_chunks;
    }

    if (!ctx->sync.fp || version != ctx->sync.version) return;

    fseek(ctx->sync.fp, (long)chunk_idx * SYNC_CHUNK_SIZE, SEEK_SET);
    fwrite(payload + sizeof(hdr), 1, data_len, ctx->sync.fp);
    ctx->sync.received_chunks++;

    if (ctx->sync.received_chunks >= ctx->sync.total_chunks) {
        fclose(ctx->sync.fp);
        ctx->sync.fp = NULL;

        int r = merge_auto(opath, spath, opath);
        if (r == 1) {
            printf("[fail] files not mergeable, need manual handling: ./tuimerge %s %s %s\n", opath, spath, opath);
            return;
        } else if (r < 0) {
            fprintf(stderr, "[sync] merge I/O error\n");
            return;
        }
        update_consensus_version(vpath, ctx->sync.version);
        if (sender_port > 0) {
            send_file_chunks(sender_ip, sender_port, opath, ctx->sync.version);
        }
        printf("[sync] complete! (v%d)", ctx->sync.version);
    }
}

int tcp_ext_receive(node_ctx_t *ctx) {
    struct sockaddr_in client_addr = {0};
    socklen_t client_len = sizeof(client_addr);

    int client_fd = accept(ctx->tcp_fd, (struct sockaddr *)&client_addr, &client_len);
    if (client_fd < 0) return -1;

    char sender_ip[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, &client_addr.sin_addr, sender_ip, sizeof(sender_ip));

    tcp_ext_header_t hdr;
    if (recv_all(client_fd, &hdr, sizeof(hdr)) < 0 ||
        ntohl(hdr.magic) != TCP_EXT_MAGIC ||
        hdr.version != PROTO_VERSION) {
        close(client_fd);
        return -1;
    }

    uint32_t payload_len = ntohl(hdr.payload_len);
    if (payload_len > MAX_TCP_PAYLOAD) {
        close(client_fd);
        return -1;
    }
    uint8_t *payload = NULL;
    if (payload_len > 0) {
        payload = malloc(payload_len + 1);
        if (!payload || recv_all(client_fd, payload, payload_len) < 0) {
            free(payload);
            close(client_fd);
            return -1;
        }
        payload[payload_len] = '\0';
    }

    tcp_recv_action(ctx, sender_ip, hdr.msg_type, payload, payload_len);

    free(payload);
    close(client_fd);
    return 0;
}

void broadcast_tcp_data(const node_ctx_t *ctx, const void *data, uint32_t data_len) {
    for (size_t i = 0; i < ctx->peer_count; i++) {
        if (tcp_ext_send(ctx->peers[i].ip, ctx->peers[i].tcp_port, MSG_TCP_DATA, data, data_len) < 0) {
            fprintf(stderr, "[warn] failed sending data to %s (%s:%d)\n", ctx->peers[i].id, ctx->peers[i].ip, ctx->peers[i].tcp_port);
        }
    }
}

int node_init(node_ctx_t *ctx, const char *node_id) {
    memset(ctx, 0, sizeof(*ctx));
    get_local_ip(ctx->local_ip, sizeof(ctx->local_ip));

    ctx->udp_fd = udp_ext_create_socket(UDP_PORT, 0);
    if (ctx->udp_fd < 0) {
        perror("[fail] udp socket");
        return -1;
    }

    ctx->tcp_fd = tcp_ext_create_server(&ctx->tcp_port);
    if (ctx->tcp_fd < 0) {
        perror("[fail] tcp server");
        close(ctx->udp_fd);
        ctx->udp_fd = -1;
        return -1;
    }

    if (node_id && node_id[0] != '\0') {
        snprintf(ctx->id, sizeof(ctx->id), "%s", node_id);
    } else {
        snprintf(ctx->id, sizeof(ctx->id), "%s:%d", ctx->local_ip, ctx-> tcp_port);
    }

    printf("[ok] node '%s' listening on tcp %s:%d (udp %d)\n", ctx->id, ctx->local_ip, ctx->tcp_port, UDP_PORT);
    return 0;
}

void node_cleanup(node_ctx_t *ctx) {
    if (ctx->udp_fd >= 0) close(ctx->udp_fd);
    if (ctx->tcp_fd >= 0) close(ctx->tcp_fd);
    ctx->udp_fd = -1;
    ctx->tcp_fd = -1;
}
