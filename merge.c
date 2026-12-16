#include "merge.h"
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char local_lines[MAX_LINES][MAX_LEN];
static char remote_lines[MAX_LINES][MAX_LEN];
static char merged_lines[MAX_LINES * 2][MAX_LEN];

static int local_count = 0;
static int remote_count = 0;
static int merged_count = 0;

static line_state_t line_states[MAX_LINES];
static int merged_source_line[MAX_LINES * 2];

static void add_merged_line(const char *line, int source_l) {
    if (merged_count < MAX_LINES * 2) {
        snprintf(merged_lines[merged_count], MAX_LEN, "%s", line);
        merged_source_line[merged_count] = source_l;
        merged_count++;
    }
}

static int read_lines(const char *path, char lines[MAX_LINES][MAX_LEN]) {
    FILE *fp = fopen(path, "r");
    if (!fp) return -1;

    int cnt = 0;
    while (cnt < MAX_LINES && fgets(lines[cnt], MAX_LEN, fp)) {
        size_t len = strlen(lines[cnt]);
        while (len > 0 && (lines[cnt][len - 1] == '\n' || lines[cnt][len - 1] == '\r')) {
            lines[cnt][--len] = '\0';
        }
        cnt++;
    }

    fclose(fp);
    return cnt;
}

int load_files(const char *path1, const char *path2) {
    merged_count = 0;
    memset(line_states, 0, sizeof(line_states));
    local_count = read_lines(path1, local_lines);
    remote_count = read_lines(path2, remote_lines);
    if (local_count < 0 || remote_count < 0) return -1;
    return 0;
}

int save_merged(const char *out) {
    FILE *fp = fopen(out, "w");
    if (!fp) return -1;

    for (int i = 0; i < merged_count; i++) {
        fprintf(fp, "%s\n", merged_lines[i]);
    }

    fclose(fp);
    return 0;
}

int get_local_count() {
    return local_count;
}

int get_remote_count() {
    return remote_count;
}

int get_merged_count() {
    return merged_count;
}

int get_total_lines() {
    return local_count > remote_count ? local_count : remote_count;
}

const char *get_local_line(int l) {
    return (l >= 0 && l < local_count) ? local_lines[l] : "";
}
const char *get_remote_line(int l) {
    return (l >= 0 && l < remote_count) ? remote_lines[l] : "";
}
const char *get_merged_line(int l) {
    return (l >= 0 && l < merged_count) ? merged_lines[l] : "";
}

int conflict_check(int l) {
    if (l < 0 || l >= local_count || l >= remote_count) {
        return 1;
    }

    return strcmp(local_lines[l], remote_lines[l]);
}

void merge(int l) {
    if (l < 0 || l >= MAX_LINES || line_states[l] != STATE_UNMERGED) return;
    if (!conflict_check(l)) {
        add_merged_line(local_lines[l], l);
        line_states[l] = STATE_MERGED_CLEAN;
    }
}

void conflict_action(merge_defs *def) {
    if (!def) return;
    int l = def->line;
    if (l < 0 || l >= MAX_LINES || line_states[l] != STATE_UNMERGED) return;

    switch ((action)def->diff) {
        case ACCEPT_INCOMING:
            if (l < remote_count) {
                add_merged_line(remote_lines[l], l);
                line_states[l] = STATE_ACCEPT_INCOMING;
            }
            break;
        case REJECT_INCOMING:
            if (l < local_count) {
                add_merged_line(local_lines[l], l);
                line_states[l] = STATE_REJECT_INCOMING;
            }
            break;
        case ACCEPT_BOTH: {
            int added = 0;
            if (l < local_count) {
                add_merged_line(local_lines[l], l);
                added = 1;
            }
            if (l < remote_count) {
                add_merged_line(remote_lines[l], l);
                added = 1;
            }
            if (added) line_states[l] = STATE_ACCEPT_BOTH;
            break;
        }
        default:
            break;
    }
}

int revert_line(int l) {
    if (l < 0 || l >= MAX_LINES || line_states[l] == STATE_UNMERGED) return -1;
    int widx = 0;
    for (int read_idx = 0; read_idx < merged_count; read_idx++) {
        if (merged_source_line[read_idx] != l) {
            if (widx != read_idx) {
                memcpy(merged_lines[widx], merged_lines[read_idx], MAX_LEN);
                merged_source_line[widx] = merged_source_line[read_idx];
            }
            widx++;
        }
    }

    merged_count = widx;
    line_states[l] = STATE_UNMERGED;
    return 0;
}

int is_line_merged(int l) {
    if (l < 0 || l >= MAX_LINES) return 0;
    return line_states[l] != STATE_UNMERGED;
}

int is_mergeable(const char *path1, const char *path2) {
    FILE *p1 = fopen(path1, "r");
    if (p1 == NULL) {
        printf("[fail] failed to open %s", path1);
        return 1;
    }
    FILE *p2 = fopen(path2, "r");
    if (p2 == NULL) {
        printf("[fail] failed to open %s", path2);
        return 1;
    }

    char line1[MAX_LEN];
    char line2[MAX_LEN];

    while (fgets(line1, MAX_LEN, p1) && fgets(line2, MAX_LEN, p2)) {
        if (strcmp(line1, line2) != 0) {
            printf("[fail] do not match");
            fclose(p1);
            fclose(p2);
            return 1;
        }
    }

    int result = (feof(p1) && feof(p2));
    fclose(p1);
    fclose(p2);

    return result;
}

int merge_ctx_has_conflicts(const merge_ctx_t *ctx) {
    int tot = ctx->local_count > ctx->remote_count ? ctx->local_count : ctx->remote_count;
    for (int i = 0; i < tot; i++) {
        if (merge_ctx_conflict_check(ctx, i) != 0) {
            return 1;
        }
    }
    return 0;
}

int merge_auto(const char *local_path, const char *remote_path, const char *out_path) {
    merge_ctx_t *ctx = calloc(1, sizeof(*ctx));
    if (!ctx) return -1;

    if (merge_ctx_load(ctx, local_path, remote_path) < 0) {
        free(ctx);
        return -1;
    }

    if (merge_ctx_has_conflicts(ctx)) {
        free(ctx);
        return 1;
    }

    int tot = ctx->local_count > ctx->remote_count ? ctx->local_count : ctx->remote_count;
    for (int l = 0; l < tot; l++) {
        merge_ctx_line(ctx, l);
    }

    int rc = merge_ctx_save(ctx, out_path);
    free(ctx);
    return (rc == 0) ? 0 : -1;
}
