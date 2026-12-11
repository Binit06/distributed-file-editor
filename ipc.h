#ifndef IPC_H
#define IPC_H

#include <stdio.h>
#include <stdlib.h>

static inline void get_ipc_sock_path(char *buf, size_t size) {
    const char *tmp = getenv("TMPDIR");
    if (!tmp || tmp[0] == '\0') {
        tmp = "/tmp";
    }
    snprintf(buf, size, "%s/syncnode.sock", tmp);
}

#endif
