#include "network.h"
#include "merge.h"
#include "workspace.h"

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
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

static int lookup_peer_port(const node_ctx_t *ctx, const char *ip) {
    for (size_t i = 0; i < ctx->peer_count; i++) {
        if (strcmp(ctx->peers[i].ip, ip) == 0) {
            return ctx->peers[i].tcp_port;
        }
    }

    return -1;
}

static void make_base_path(const char *rel_path, char *out, size_t out_sz) {
    snprintf(out, out_sz, "%s/%s", WEAVE_BASE_DIR, rel_path);
}

static void make_incoming_path(const char *rel_path, char *out, size_t out_sz) {
    snprintf(out, out_sz, "%s/%s", WEAVE_INCOMING_DIR, rel_path);
}


static void send_file_chunks(const char *peer_ip, int peer_port,
                             const char *rel_path, int version, uint32_t hash) {
    FILE *fp = fopen(rel_path, "rb");
    if (!fp) {
        perror("[sync] open file for sending");
        return;
    }

    fseek(fp, 0, SEEK_END);
    long fs = ftell(fp);
    rewind(fp);

    uint32_t total_chunks = (fs <= 0) ? 1 : (uint32_t)((fs + SYNC_CHUNK_SIZE - 1) / SYNC_CHUNK_SIZE);
    uint8_t buf[sizeof(sync_chunk_header_t) + SYNC_CHUNK_SIZE];
    uint32_t chunk_idx = 0;

    while (chunk_idx < total_chunks) {
        size_t n = fread(buf + sizeof(sync_chunk_header_t), 1, SYNC_CHUNK_SIZE, fp);
        sync_chunk_header_t hdr = {0};
        hdr.version = htonl((uint32_t)version);
        hdr.content_hash = htonl(hash);
        hdr.chunk_idx = htonl(chunk_idx);
        hdr.total_chunks = htonl(total_chunks);
        hdr.data_len = htonl((uint32_t)n);
        snprintf(hdr.rel_path, sizeof(hdr.rel_path), "%s", rel_path);

        memcpy(buf, &hdr, sizeof(hdr));
        uint32_t pkt_len = (uint32_t)(sizeof(hdr) + n);
        if (tcp_ext_send(peer_ip, peer_port, MSG_TCP_SYNC_CHUNK, buf, pkt_len) < 0) {
            fprintf(stderr, "[sync] failed chunk %u/%u to %s:%d\n",
                    chunk_idx, total_chunks, peer_ip, peer_port);
            break;
        }
        chunk_idx++;
    }

    fclose(fp);
    printf("[sync] sent %s (v%d, %u chunks) to %s:%d\n",
           rel_path, version, chunk_idx, peer_ip, peer_port);
}


static void send_vote(const char *peer_ip, int peer_port, const char *rel_path,
                      int version, uint32_t hash, int approve) {
    sync_vote_t vote = {0};
    vote.version = htonl((uint32_t)version);
    vote.content_hash = htonl(hash);
    vote.approve = approve ? 1 : 0;
    snprintf(vote.rel_path, sizeof(vote.rel_path), "%s", rel_path);
    tcp_ext_send(peer_ip, peer_port, MSG_TCP_VOTE, &vote, sizeof(vote));
}

static void commit_version_locally(const char *rel_path, int version) {
    char base_path[256];
    make_base_path(rel_path, base_path, sizeof(base_path));
    weave_copy_file(rel_path, base_path);
    weave_state_write(version, version);
    printf("[consensus] committed %s at v%d\n", rel_path, version);
}

static void broadcast_commit(const node_ctx_t *ctx, const char *rel_path,
                             int version, uint32_t hash) {
    sync_commit_t c = {0};
    c.version = htonl((uint32_t)version);
    c.content_hash = htonl(hash);
    snprintf(c.rel_path, sizeof(c.rel_path), "%s", rel_path);

    for (size_t i = 0; i < ctx->peer_count; i++) {
        tcp_ext_send(ctx->peers[i].ip, ctx->peers[i].tcp_port,
                     MSG_TCP_COMMIT, &c, sizeof(c));
    }
}

static void finish_poll_consensus(node_ctx_t *ctx) {
    ctx->cons.active = 0;
    if (ctx->cons.received == 0) return;

    int local_ver = 0, cons_ver = 0;
    weave_state_read(&local_ver, &cons_ver);

    int best_ver = cons_ver;
    const consensus_vote_t *best_peer = NULL;
    for (size_t i = 0; i < ctx->cons.received; i++) {
        if (ctx->cons.votes[i].version > best_ver) {
            best_ver = ctx->cons.votes[i].version;
            best_peer = &ctx->cons.votes[i];
        }
    }

    if (best_peer && ctx->cons.rel_path[0] != '\0') {
        sync_req_t req = {0};
        req.version = htonl((uint32_t)best_ver);
        snprintf(req.rel_path, sizeof(req.rel_path), "%s", ctx->cons.rel_path);
        tcp_ext_send(best_peer->ip, best_peer->tcp_port,
                     MSG_TCP_SYNC_REQ, &req, sizeof(req));
    }
}


static void handle_sync_chunk(node_ctx_t *ctx, const char *sender_ip, const uint8_t *payload, uint32_t payload_len) {
    if (!payload || payload_len < sizeof(sync_chunk_header_t)) return;
    sync_chunk_header_t hdr;
    memcpy(&hdr, payload, sizeof(hdr));
    hdr.rel_path[REL_PATH_LEN - 1] = '\0';

    if (weave_validate_relpath(hdr.rel_path) < 0) return;

    int version = (int)ntohl(hdr.version);
    uint32_t content_hash = ntohl(hdr.content_hash);
    uint32_t chunk_idx = ntohl(hdr.chunk_idx);
    uint32_t total_chunks = ntohl(hdr.total_chunks);
    uint32_t data_len = ntohl(hdr.data_len);

    if (sizeof(hdr) + data_len > payload_len) return;

    int local_ver = 0, cons_ver = 0;
    weave_state_read(&local_ver, &cons_ver);
    int sender_port = lookup_peer_port(ctx, sender_ip);

    if (cons_ver >= 0 && version == cons_ver) return;
    if (cons_ver >= 0 && version < cons_ver) {
        if (chunk_idx == 0 && sender_port > 0) {
            int ok = 0;
            uint32_t h = weave_hash_file(hdr.rel_path, &ok);
            if (ok) send_file_chunks(sender_ip, sender_port, hdr.rel_path, cons_ver, h);
        }
        return;
    }

    int have_local = (access(hdr.rel_path, F_OK) == 0);
    if (have_local) {
        int ok = 0;
        uint32_t cur_hash = weave_hash_file(hdr.rel_path, &ok);
        if (ok && cur_hash == content_hash) {
            if (sender_port > 0) {
                send_vote(sender_ip, sender_port, hdr.rel_path, version, cur_hash, 1);
            }
            return;
        }
    }

    char inc_path[256];
    make_incoming_path(hdr.rel_path, inc_path, sizeof(inc_path));

    if (chunk_idx == 0) {
        if (ctx->sync.fp) fclose(ctx->sync.fp);
        if (weave_ensure_parent_dirs(inc_path) < 0) return;
        ctx->sync.fp = fopen(inc_path, "wb");
        if (!ctx->sync.fp) {
            perror("[sync] open incmoing");
            return;
        }
        ctx->sync.version = version;
        ctx->sync.content_hash = content_hash;
        ctx->sync.received_chunks = 0;
        ctx->sync.total_chunks = total_chunks;
        snprintf(ctx->sync.rel_path, sizeof(ctx->sync.rel_path), "%s", hdr.rel_path);
        snprintf(ctx->sync.sender_ip, sizeof(ctx->sync.sender_ip), "%s", sender_ip);
    }

    if (!ctx->sync.fp || version != ctx->sync.version ||
        strcmp(ctx->sync.rel_path, hdr.rel_path) != 0) {
        return;
    }

    fseek(ctx->sync.fp, (long)chunk_idx * SYNC_CHUNK_SIZE, SEEK_SET);
    if (data_len > 0) {
        fwrite(payload + sizeof(hdr), 1, data_len, ctx->sync.fp);
    }
    ctx->sync.received_chunks++;

    if (ctx->sync.received_chunks < ctx->sync.total_chunks) return;
    fclose(ctx->sync.fp);
    ctx->sync.fp = NULL;

    int hash_ok = 0;
    uint32_t got_hash = weave_hash_file(inc_path, &hash_ok);
    if (!hash_ok || got_hash != ctx->sync.content_hash) {
        fprintf(stderr, "[sync] checksum mismatch on %s\n", hdr.rel_path);
        remove(inc_path);
        return;
    }

    if (!have_local) {
        if (weave_copy_file(inc_path, hdr.rel_path) < 0) return;
        remove(inc_path);
        weave_state_write(version, cons_ver);
        if (sender_port > 0) {
            send_vote(sender_ip, sender_port, hdr.rel_path, version, got_hash, 1);
        }
        printf("[sync] received new file %s (v%d)\n", hdr.rel_path, version);
        return;
    }

    char base_path[256];
    make_base_path(hdr.rel_path, base_path, sizeof(base_path));
    const char *base_args = (access(base_path, F_OK) == 0) ? base_path : NULL;

    int r = merge_auto(base_args, hdr.rel_path, inc_path, hdr.rel_path);
    if (r == 1) {
        ctx->pending_merge = 1;
        ctx->pending_ver = version;
        ctx->pending_hash = content_hash;
        snprintf(ctx->pending_file, sizeof(ctx->pending_file), "%s", hdr.rel_path);
        snprintf(ctx->pending_sender_ip, sizeof(ctx->pending_sender_ip), "%s", sender_ip);
        printf("[conflict] %s needs manual merge -> weave merge %s\n", hdr.rel_path, hdr.rel_path);
        return;
    } else if (r < 0) {
        fprintf(stderr, "[sync] merge error on %s\n", hdr.rel_path);
        return;
    }

    remove(inc_path);
    weave_state_write(version, cons_ver);

    int ok2 = 0;
    uint32_t merged_hash = weave_hash_file(hdr.rel_path, &ok2);
    if (!ok2) return;

    if (ctx->cons.active && ctx->cons.proposing &&
        strcmp(ctx->cons.rel_path, hdr.rel_path) == 0 &&
        version == ctx->cons.target_version) {
        ctx->cons.target_hash = merged_hash;
    }

    if (sender_port > 0) {
        if (merged_hash == content_hash) {
            send_vote(sender_ip, sender_port, hdr.rel_path, version, merged_hash, 1);
        } else {
            send_file_chunks(sender_ip, sender_port, hdr.rel_path, version, merged_hash);
        }
    }
    printf("[sync] auto-merged %s (v%d)\n", hdr.rel_path, version);
}

static void handle_vote(node_ctx_t *ctx, const char *sender_ip, const uint8_t *payload, uint32_t payload_len) {
    if (!ctx->cons.active || !ctx->cons.proposing || 
        !payload || payload_len < sizeof(sync_vote_t)) {
        return;
    }

    sync_vote_t v;
    memcpy(&v, payload, sizeof(v));
    v.rel_path[REL_PATH_LEN - 1] = '\0';

    int version = (int)ntohl(v.version);
    uint32_t hash = ntohl(v.content_hash);
    if (version != ctx->cons.target_version ||
        hash != ctx->cons.target_hash ||
        strcmp(v.rel_path, ctx->cons.rel_path) != 0) {
        return;
    }

    for (size_t i = 0; i < ctx->cons.received; i++) {
        if (strcmp(ctx->cons.votes[i].ip, sender_ip) == 0) return;
    }

    if (ctx->cons.received < MAX_PEERS) {
        consensus_vote_t *slot = &ctx->cons.votes[ctx->cons.received++];
        snprintf(slot->ip, sizeof(slot->ip), "%s", sender_ip);
        slot->tcp_port = lookup_peer_port(ctx, sender_ip);
        slot->version = version;
        slot->hash = hash;
        slot->approve = v.approve ? 1 : 0;
    }

    size_t yes = 1;
    for (size_t i = 0; i < ctx->cons.received; i++) {
        if (ctx->cons.votes[i].approve) yes++;
    }

    size_t total = ctx->peer_count + 1;
    size_t majority = (total / 2) + 1;
    if (yes >= majority) {
        ctx->cons.active = 0;
        ctx->cons.proposing = 0;
        commit_version_locally(ctx->cons.rel_path, ctx->cons.target_version);
        broadcast_commit(ctx, ctx->cons.rel_path, ctx->cons.target_version, ctx->cons.target_hash);
    }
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
            int local_ver = -1, cons_ver = -1;
            if (weave_state_read(&local_ver, &cons_ver) < 0) return;
            int peer_port = lookup_peer_port(ctx, sender_ip);
            if (peer_port > 0) {
                uint32_t net_ver = htonl((uint32_t)cons_ver);
                tcp_ext_send(sender_ip, peer_port, MSG_TCP_CONSENSUS_REV, &net_ver, sizeof(net_ver));
            }
            break;
        }
        case MSG_TCP_CONSENSUS_REV: {
            if (!ctx->cons.active || ctx->cons.proposing ||
                !payload || payload_len < sizeof(uint32_t)) {
                break;
            }
            uint32_t net_ver = 0;
            memcpy(&net_ver, payload, sizeof(net_ver));
            int peer_ver = (int)ntohl(net_ver);

            for (size_t i = 0; i < ctx->cons.received; i++) {
                if (strcmp(ctx->cons.votes[i].ip, sender_ip) == 0) return;
            }

            if (ctx->cons.received < MAX_PEERS) {
                consensus_vote_t *vote = &ctx->cons.votes[ctx->cons.received++];
                snprintf(vote->ip, sizeof(vote->ip), "%s", sender_ip);
                vote->tcp_port = lookup_peer_port(ctx, sender_ip);
                vote->version = peer_ver;
            }
            if (ctx->cons.received >= ctx->cons.expected) {
                finish_poll_consensus(ctx);
            }
            break;
        }
        case MSG_TCP_SYNC_REQ: {
            if (!payload || payload_len < sizeof(sync_req_t)) break;
            sync_req_t req;
            memcpy(&req, payload, sizeof(req));
            req.rel_path[REL_PATH_LEN - 1]='\0';
            if (weave_validate_relpath(req.rel_path) < 0) break;

            int local_ver = -1, cons_ver = -1;
            weave_state_read(&local_ver, &cons_ver);
            int peer_port = lookup_peer_port(ctx, sender_ip);
            int ok = 0;
            uint32_t h = weave_hash_file(req.rel_path, &ok);
            if (ok && peer_port > 0 && cons_ver >= (int)ntohl(req.version)) {
                send_file_chunks(sender_ip, peer_port, req.rel_path, cons_ver, h);
            }
            break;
        }
        case MSG_TCP_SYNC_CHUNK:
            handle_sync_chunk(ctx, sender_ip, payload, payload_len);
            break;
        case MSG_TCP_VOTE:
            handle_vote(ctx, sender_ip, payload, payload_len);
            break;
        case MSG_TCP_COMMIT: {
            if (!payload || payload_len < sizeof(sync_commit_t)) break;
            sync_commit_t c;
            memcpy(&c, payload, sizeof(c));
            c.rel_path[REL_PATH_LEN - 1] = '\0';
            if (weave_validate_relpath(c.rel_path) < 0) break;

            int ver = (int)ntohl(c.version);
            uint32_t exp_hash = ntohl(c.content_hash);
            int ok = 0;
            uint32_t my_hash = weave_hash_file(c.rel_path, &ok);
            if (ok && my_hash == exp_hash) {
                commit_version_locally(c.rel_path, ver);
            } else {
                int peer_port = lookup_peer_port(ctx, sender_ip);
                if (peer_port > 0) {
                    sync_req_t req = {0};
                    snprintf(req.rel_path, sizeof(req.rel_path), "%s", c.rel_path);
                    tcp_ext_send(sender_ip, peer_port, MSG_TCP_SYNC_REQ, &req, sizeof(req));
                }
            }
            break;
        }
        default:
            printf("[warn] unknoooown person fuck him : %s", sender_ip);
            break;
    }
}

void start_consensus(node_ctx_t *ctx) {
    if (ctx->peer_count == 0) return;
    memset(&ctx->cons, 0, sizeof(ctx->cons));
    ctx->cons.active = 1;
    ctx->cons.proposing = 0;
    ctx->cons.started_at = time(NULL);

    for (size_t i = 0; i < ctx->peer_count; i++) {
        if (tcp_ext_send(ctx->peers[i].ip, ctx->peers[i].tcp_port, MSG_TCP_CONSENSUS, NULL, 0) == 0) {
            ctx->cons.expected++;
        }
    }
    if (ctx->cons.expected == 0) ctx->cons.active = 0;
}

void tick_consensus(node_ctx_t *ctx, int timeout) {
    if (!ctx->cons.active) return;
    if (difftime(time(NULL), ctx->cons.started_at) > timeout) {
        if (ctx->cons.proposing) {
            printf("[timeout] vote timed out for %s (v%d)\n", ctx->cons.rel_path, ctx->cons.target_version);
            ctx->cons.active = 0;
            ctx->cons.proposing = 0;
        } else {
            finish_poll_consensus(ctx);
        }
    }
}

int weave_propose_sync(node_ctx_t *ctx, const char *rel_path) {
    if (weave_validate_relpath(rel_path) < 0) return -1;

    int ok = 0;
    uint32_t hash = weave_hash_file(rel_path, &ok);
    if (!ok) {
        fprintf(stderr, "[sync] cannot read %s\n", rel_path);
        return -1;
    }

    int local_ver = 0, cons_ver = 0;
    if (weave_state_read(&local_ver, &cons_ver) < 0) {
        local_ver = 0;
        cons_ver = 0;
    }

    int next_ver = cons_ver + 1;
    weave_state_write(next_ver, cons_ver);

    if (ctx->peer_count == 0) {
        commit_version_locally(rel_path, next_ver);
        return 0;
    }

    memset(&ctx->cons, 0, sizeof(ctx->cons));
    ctx->cons.active = 1;
    ctx->cons.proposing = 1;
    ctx->cons.started_at = time(NULL);
    ctx->cons.target_version = next_ver;
    ctx->cons.target_hash = hash;
    ctx->cons.expected = ctx->peer_count;
    snprintf(ctx->cons.rel_path, sizeof(ctx->cons.rel_path), "%s", rel_path);

    for (size_t i = 0; i < ctx->peer_count; i++) {
        send_file_chunks(ctx->peers[i].ip, ctx->peers[i].tcp_port, rel_path, next_ver, hash);
    }
    return 0;
}

int weave_notify_merged(node_ctx_t *ctx, const char *rel_path) {
    if (!ctx->pending_merge || strcmp(ctx->pending_file, rel_path) != 0) {
        return -1;
    }

    char inc_path[256];
    make_incoming_path(rel_path, inc_path, sizeof(inc_path));
    remove(inc_path);

    int ok = 0;
    uint32_t merged_hash = weave_hash_file(rel_path, &ok);
    if (!ok) return -1;

    int local_ver = 0, cons_ver = 0;
    weave_state_read(&local_ver, &cons_ver);
    weave_state_write(ctx->pending_ver, cons_ver);

    int sender_port = lookup_peer_port(ctx, ctx->pending_sender_ip);
        if (sender_port > 0) {
        if (merged_hash == ctx->pending_hash) {
            send_vote(ctx->pending_sender_ip, sender_port, rel_path,
                      ctx->pending_ver, merged_hash, 1);
        } else {
            send_file_chunks(ctx->pending_sender_ip, sender_port, rel_path,
                             ctx->pending_ver, merged_hash);
        }
    }

    ctx->pending_merge = 0;
    return 0;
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
            fprintf(stderr, "[fail] why are you even using this, this actually does nothing");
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
        snprintf(ctx->id, sizeof(ctx->id), "%s:%d", ctx->local_ip, ctx->tcp_port);
    }

    printf("[ok] node '%s' is listening on tcp %s:%d (udp %d)\n", ctx->id, ctx->local_ip, ctx->tcp_port, UDP_PORT);
    return 0;
}

void node_cleanup(node_ctx_t *ctx) {
    if (ctx->udp_fd >= 0) close(ctx->udp_fd);
    if (ctx->tcp_fd >= 0) close(ctx->tcp_fd);
    if (ctx->sync.fp) fclose(ctx->sync.fp);
    ctx->udp_fd = -1;
    ctx->tcp_fd = -1;
    ctx->sync.fp = NULL;
}
