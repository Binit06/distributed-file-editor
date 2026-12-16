#ifndef IPC_H
#define IPC_H

#include "workspace.h"

#include <cstdint>
#include <stdio.h>
#include <stdlib.h>

static inline void get_ipc_sock_path(char *buf, size_t size) {
    const char *tmp = getenv("TMPDIR");
    if (!tmp || tmp[0] == '\0') tmp = "/tmp";

    char root[1024];
    uint32_t h = 2166136261u;
    if (weave_ws_find_root(root, sizeof(root)) == 0) {
        for (const char *p = root; *p; p++) {
            h ^= (uint8_t)(*p);
            h *= 16777619u;
        }
    }
    snprintf(buf, size, "%s/weave-%08x.sock", tmp, h);
}

#endif
