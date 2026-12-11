#include "ipc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

static int send_cmd(const char *cmd) {
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) {
        perror("socket");
        return -1;
    }

    struct sockaddr_un addr = {0};
    addr.sun_family = AF_UNIX;
    strncpy(addr.sun_path, IPC_SOCK_PATH, sizeof(addr.sun_path) - 1);

    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        fprintf(stderr, "[fail] cannot connect to daemon at %s\n", IPC_SOCK_PATH);
        close(fd);
        return -1;
    }

    write(fd, cmd, strlen(cmd));

    char buf[1024];
    ssize_t n;
    while ((n = read(fd, buf, sizeof(buf) - 1)) > 0) {
        buf[n] = '\0';
        fputs(buf, stdout);
    }

    close(fd);
    return 0;
}
int main(int argc, char **argv) {
    // One-shot mode: ./node-cli send hello world
    if (argc > 1) {
        char cmd[512] = {0};
        for (int i = 1; i < argc; i++) {
            strncat(cmd, argv[i], sizeof(cmd) - strlen(cmd) - 1);
            if (i + 1 < argc) {
                strncat(cmd, " ", sizeof(cmd) - strlen(cmd) - 1);
            }
        }
        return send_cmd(cmd) < 0 ? 1 : 0;
    }

    // Interactive shell mode: ./node-cli
    char line[512];
    for (;;) {
        printf("node> ");
        fflush(stdout);
        if (!fgets(line, sizeof(line), stdin)) break;

        line[strcspn(line, "\r\n")] = '\0';
        if (line[0] == '\0') continue;
        if (strcmp(line, "exit") == 0) break;

        send_cmd(line);
        if (strcmp(line, "quit") == 0) break;
    }

    return 0;
}
