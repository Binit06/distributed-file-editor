#include "weave/workspace.h"

#include <errno.h>
#include <libgen.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int mkdir_p_single(const char *path) {
    if (mkdir(path, 0755) == 0 || errno == EEXIST) {
        return 0;
    }
    return -1;
}

int weave_ws_is_initialized() {
    struct stat st;
    return (stat(WEAVE_DIR, &st) == 0 && S_ISDIR(st.st_mode) && access(WEAVE_STATE_FILE, F_OK) == 0);
}

int weave_ws_init() {
    if (mkdir_p_single(WEAVE_DIR) < 0 ||
        mkdir_p_single(WEAVE_BASE_DIR) < 0 ||
        mkdir_p_single(WEAVE_INCOMING_DIR) < 0) {
        perror("[fail] mkdir .weave");
        return -1;
    }

    if (access(WEAVE_STATE_FILE, F_OK) != 0) {
        if (weave_state_write(0, 0) < 0) {
            return -1;
        }
    }
    return 0;
}

int weave_ws_find_root(char *root_out, size_t size) {
    char cur[1024];
    if (!getcwd(cur, sizeof(cur))) return -1;
    while (1) {
        char probe[1100];
        snprintf(probe, sizeof(probe), "%s/%s", cur, WEAVE_DIR);
        struct stat st;
        if (stat(probe, &st) == 0 && S_ISDIR(st.st_mode)) {
            snprintf(root_out, size, "%s", cur);
            return 0;
        }
        char *slash = strrchr(cur, '/');
        if (!slash) return -1;
        if (slash == cur) {
            if (strcmp(cur, "/") == 0) return -1;
            cur[1] = '\0';
        } else {
            *slash = '\0';
        }
    }
}

int weave_state_read(int *local_ver, int *consensus_ver) {
    if (local_ver) *local_ver = -1;
    if (consensus_ver) *consensus_ver = -1;

    FILE *fp = fopen(WEAVE_STATE_FILE, "r");
    if (!fp) return -1;

    int l = -1, c = -1;
    int scanned = fscanf(fp, "%d %d", &l, &c);
    fclose(fp);

    if (scanned != 2) return -1;
    if (local_ver) *local_ver = l;
    if (consensus_ver) *consensus_ver = c;
    return 0;
}

int weave_state_write(int local_ver, int consensus_ver) {
    const char *tmp_path = WEAVE_DIR "/state.tmp";
    FILE *fp = fopen(tmp_path, "w");
    if (!fp) return -1;

    fprintf(fp, "%d %d\n", local_ver, consensus_ver);
    if (fclose(fp) != 0) return -1;

    return rename(tmp_path, WEAVE_STATE_FILE);
}

int weave_validate_relpath(const char *rel_path) {
    if (!rel_path || rel_path[0] == '\0' || rel_path[0] == '/') return -1;
    if (strchr(rel_path, '\\') != NULL) return -1;

    const char *p = rel_path;
    while(*p) {
        if (p[0] == '.' && p[1] == '.' && (p[2] == '/' || p[2] == '\0')) {
            return -1;
        }
        const char *next = strchr(p, '/');
        if (!next) break;
        p = next + 1;
    }
    return 0;
}

int weave_ensure_parent_dirs(const char *file_path) {
    char buf[512];
    if (snprintf(buf, sizeof(buf), "%s", file_path) >= (int)sizeof(buf)) return -1;
    for (char *p = buf + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            if (mkdir_p_single(buf) < 0) return -1;
            *p = '/';
        }
    }
    return 0;
}

int weave_copy_file(const char *src_path, const char *dest_path) {
    if (weave_ensure_parent_dirs(dest_path) < 0) return -1;

    FILE *in = fopen(src_path, "rb");
    if (!in) return -1;
    FILE *out = fopen(dest_path, "wb");
    if (!out) {
        fclose(in);
        return -1;
    }
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), in)) > 0) {
        if (fwrite(buf, 1, n, out) != n) {
            fclose(in);
            fclose(out);
            return -1;
        }
    }

    fclose(in);
    return (fclose(out) == 0) ? 0 : -1;
}

uint32_t weave_hash_file(const char *path, int *ok) {
    if (ok) *ok = 0;
    FILE *fp = fopen(path, "rb");
    if (!fp) return 0;

    uint32_t hash = 2166136261u; // FNV-1a 32-bit
    uint8_t buf[4096];
    size_t n;

    while((n = fread(buf, 1, sizeof(buf), fp)) > 0) {
        for (size_t i = 0; i < n; i++) {
            hash ^= buf[i];
            hash *= 16777619u;
        }
    }
    fclose(fp);
    if (ok) *ok = 1;
    return hash;
}
