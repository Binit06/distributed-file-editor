#include "merge.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void add_merged_line(merge_ctx_t *ctx, const char *line, int source_l) {
    if (ctx->merged_count < MAX_LINES * 2) {
        snprintf(ctx->merged_lines[ctx->merged_count], MAX_LEN, "%s", line);
        ctx->merged_source_line[ctx->merged_count] = source_l;
        ctx->merged_count++;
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

static int lines_eq(int has1, const char *s1, int has2, const char *s2) {
    if (has1 != has2) return 0;
    if (!has1) return 1;

    return strcmp(s1, s2) == 0;
}

static int resolve_clean_line(const merge_ctx_t *ctx, int l, const char **out_line) {
    int has_l = (l >= 0 && l < ctx->local_count);
    int has_r = (l >= 0 && l < ctx->remote_count);
    int has_b = (ctx->has_base && l >= 0 && l < ctx->base_count);

    const char *ls = has_l ? ctx->local_lines[l] : "";
    const char *rs = has_r ? ctx->remote_lines[l] : "";
    const char *bs = has_b ? ctx->base_lines[l] : "";

    if (lines_eq(has_l, ls, has_r, rs)) {
        *out_line = has_l ? ls : NULL;
        return 0;
    }

    if (ctx->has_base && lines_eq(has_l, ls, has_b, bs)) {
        *out_line = has_r ? rs : NULL;
        return 0;
    }

    if (ctx->has_base && lines_eq(has_r, rs, has_b, bs)) {
        *out_line = has_l ? ls : NULL;
        return 0;
    }

    return 1;
}

int merge_ctx_load(merge_ctx_t *ctx, const char *base_path,
                   const char *local_path, const char *remote_path) {
    if (!ctx || !local_path || !remote_path) return -1;

    memset(ctx, 0, sizeof(*ctx));

    ctx->local_count = read_lines(local_path, ctx->local_lines);
    ctx->remote_count = read_lines(remote_path, ctx->remote_lines);

    if (ctx->local_count < 0 || ctx->remote_count < 0) return -1;

    if (base_path) {
        int bc = read_lines(base_path, ctx->base_lines);

        if (bc >= 0) {
            ctx->base_count = bc;
            ctx->has_base = 1;
        }
    }

    return 0;
}

int merge_ctx_save(const merge_ctx_t *ctx, const char *out_path) {
    if (!ctx || !out_path) return -1;

    FILE *fp = fopen(out_path, "w");
    if (!fp) return -1;

    for (int i = 0; i < ctx->merged_count; i++) {
        fprintf(fp, "%s\n", ctx->merged_lines[i]);
    }

    return (fclose(fp) == 0) ? 0 : -1;
}

int merge_ctx_total_lines(const merge_ctx_t *ctx) {
    int tot = ctx->local_count > ctx->remote_count
        ? ctx->local_count
        : ctx->remote_count;

    if (ctx->has_base && ctx->base_count > tot) {
        tot = ctx->base_count;
    }

    return tot;
}

const char *merge_ctx_local_line(const merge_ctx_t *ctx, int l) {
    return (l >= 0 && l < ctx->local_count) ? ctx->local_lines[l] : "";
}

const char *merge_ctx_remote_line(const merge_ctx_t *ctx, int l) {
    return (l >= 0 && l < ctx->remote_count) ? ctx->remote_lines[l] : "";
}

const char *merge_ctx_merged_line(const merge_ctx_t *ctx, int l) {
    return (l >= 0 && l < ctx->merged_count) ? ctx->merged_lines[l] : "";
}

int merge_ctx_conflict_check(const merge_ctx_t *ctx, int l) {
    const char *unused = NULL;

    if (!ctx || l < 0 || l >= MAX_LINES) return 1;

    return resolve_clean_line(ctx, l, &unused);
}

int merge_ctx_auto_line(merge_ctx_t *ctx, int l) {
    if (!ctx || l < 0 || l >= MAX_LINES ||
        ctx->line_states[l] != STATE_UNMERGED) {
        return 0;
    }

    const char *winner = NULL;

    if (resolve_clean_line(ctx, l, &winner) == 0) {
        if (winner) add_merged_line(ctx, winner, l);

        ctx->line_states[l] = STATE_MERGED_CLEAN;
        return 0;
    }

    return 1;
}

void merge_ctx_action(merge_ctx_t *ctx, const merge_defs *def) {
    if (!ctx || !def) return;

    int l = def->line;

    if (l < 0 || l >= MAX_LINES ||
        ctx->line_states[l] != STATE_UNMERGED) {
        return;
    }

    switch ((action)def->diff) {
        case ACCEPT_INCOMING:
            if (l < ctx->remote_count) {
                add_merged_line(ctx, ctx->remote_lines[l], l);
            }
            ctx->line_states[l] = STATE_ACCEPT_INCOMING;
            break;

        case REJECT_INCOMING:
            if (l < ctx->local_count) {
                add_merged_line(ctx, ctx->local_lines[l], l);
            }
            ctx->line_states[l] = STATE_REJECT_INCOMING;
            break;

        case ACCEPT_BOTH:
            if (l < ctx->local_count) {
                add_merged_line(ctx, ctx->local_lines[l], l);
            }

            if (l < ctx->remote_count) {
                add_merged_line(ctx, ctx->remote_lines[l], l);
            }

            ctx->line_states[l] = STATE_ACCEPT_BOTH;
            break;

        default:
            break;
    }
}

int merge_ctx_revert(merge_ctx_t *ctx, int l) {
    if (!ctx || l < 0 || l >= MAX_LINES ||
        ctx->line_states[l] == STATE_UNMERGED) {
        return -1;
    }

    int widx = 0;

    for (int read_idx = 0; read_idx < ctx->merged_count; read_idx++) {
        if (ctx->merged_source_line[read_idx] != l) {
            if (widx != read_idx) {
                memcpy(ctx->merged_lines[widx],
                       ctx->merged_lines[read_idx], MAX_LEN);

                ctx->merged_source_line[widx] =
                    ctx->merged_source_line[read_idx];
            }

            widx++;
        }
    }

    ctx->merged_count = widx;
    ctx->line_states[l] = STATE_UNMERGED;

    return 0;
}

int merge_auto(const char *base_path, const char *local_path,
               const char *remote_path, const char *out_path) {
    merge_ctx_t *ctx = calloc(1, sizeof(*ctx));
    if (!ctx) return -1;

    if (merge_ctx_load(ctx, base_path, local_path, remote_path) < 0) {
        free(ctx);
        return -1;
    }

    int tot = merge_ctx_total_lines(ctx);

    for (int l = 0; l < tot; l++) {
        if (merge_ctx_auto_line(ctx, l) != 0) {
            free(ctx);
            return 1; // Conflict found
        }
    }

    int rc = merge_ctx_save(ctx, out_path);

    free(ctx);
    return (rc == 0) ? 0 : -1;
}
