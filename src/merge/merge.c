#include "weave/merge.h"

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void add_merged_line(merge_ctx_t *ctx, const char *line, int source_hunk) {
    if (ctx->merged_count < MAX_LINES * 2) {
        snprintf(ctx->merged_lines[ctx->merged_count], MAX_LEN, "%s", line);
        ctx->merged_source_hunk[ctx->merged_count] = source_hunk;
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
static int range_eq(char a[MAX_LINES][MAX_LEN], int a0, int a1,
                    char b[MAX_LINES][MAX_LEN], int b0, int b1) {
    if ((a1 - a0) != (b1 - b0)) return 0;
    for (int i = 0; i < (a1 - a0); i++) {
        if (strcmp(a[a0 + i], b[b0 + i]) != 0) return 0;
    }
    return 1;
}

static int compute_lcs_map(char a[MAX_LINES][MAX_LEN], int na,
                           char b[MAX_LINES][MAX_LEN], int nb,
                           int match_a[MAX_LINES]) {
    for (int i = 0; i < na; i++) match_a[i] = -1;
    if (na == 0 || nb == 0) return 0;

    size_t stride = (size_t)nb + 1;
    uint16_t *dp = calloc((size_t)(na + 1)*stride, sizeof(uint16_t));
    if (!dp) return -1;

    for (int i = na - 1; i >= 0; i--) {
        for (int j = nb - 1; j >= 0; j--) {
            if (strcmp(a[i], b[j]) == 0) {
                dp[(size_t)i*stride + (size_t)j] = (uint16_t)(1 + dp[(size_t)(i + 1) * stride + (size_t)(j + 1)]);
            } else {
                uint16_t down = dp[(size_t)(i + 1)*stride + (size_t)j];
                uint16_t right = dp[(size_t)i * stride + (size_t)(j + 1)];
                dp[(size_t)i * stride + (size_t)j] = (down >= right) ? down : right;
            }
        }
    }

    int i = 0, j = 0;
    while (i < na && j < nb) {
        if (strcmp(a[i], b[j]) == 0) {
            match_a[i] = j;
            i++;
            j++;
        } else if (dp[(size_t)(i + 1)*stride + (size_t)j] >=
                   dp[(size_t)i * stride + (size_t)(j + 1)]) {
            i++;
        } else {
            j++;
        }
    }

    free(dp);
    return 0;
}

static void push_hunk(merge_ctx_t *ctx, int l0, int l1, int r0, int r1, int conflict, int auto_from_remote) {
    if (l0 == l1 && r0 == r1) return;

    if (!conflict && ctx->hunk_count > 0) {
        merge_hunk_t *prev = &ctx->hunks[ctx->hunk_count - 1];
        if (!prev->conflict && prev->auto_from_remote == auto_from_remote && prev->l_end == l0 && prev->r_end == r0) {
            prev->l_end = l1;
            prev->r_end = r1;
            return;
        }
    }

    if (ctx->hunk_count < MAX_HUNKS) {
        merge_hunk_t *h = &ctx->hunks[ctx->hunk_count++];
        h->l_start = l0;
        h->l_end = l1;
        h->r_start = r0;
        h->r_end = r1;
        h->conflict = conflict;
        h->auto_from_remote = auto_from_remote;
        h->applied = 0;
    }
}

static int build_hunks_3way(merge_ctx_t *ctx) {
    int match_l[MAX_LINES];
    int match_r[MAX_LINES];
    if (compute_lcs_map(ctx->base_lines, ctx->base_count, ctx->local_lines, ctx->local_count, match_l) < 0 || compute_lcs_map(ctx->base_lines, ctx->base_count, ctx->remote_lines, ctx->remote_count, match_r) < 0) {
        return -1;
    }

    int b_cur = 0, l_cur = 0, r_cur = 0;

    for (int k = 0; k <= ctx->base_count; k++) {
        int is_achr = (k == ctx->base_count) || (match_l[k] >= 0 && match_r[k] >= 0);
        if (!is_achr) continue;

        int l_anc = (k < ctx->base_count) ? match_l[k] : ctx->local_count;
        int r_anc = (k < ctx->base_count) ? match_r[k] : ctx->remote_count;

        if (range_eq(ctx->local_lines, l_cur, l_anc, ctx->remote_lines, r_cur, r_anc)) {
            push_hunk(ctx, l_cur, l_anc, r_cur, r_anc, 0, 0);
        } else if (range_eq(ctx->local_lines, l_cur, l_anc, ctx->base_lines, b_cur, k)) {
            push_hunk(ctx, l_cur, l_anc, r_cur, r_anc, 0, 1);
        } else if (range_eq(ctx->remote_lines, r_cur, r_anc, ctx->base_lines, b_cur, k)) {
            push_hunk(ctx, l_cur, l_anc, r_cur, r_anc, 0, 0);
        } else {
            push_hunk(ctx, l_cur, l_anc, r_cur, r_anc, 1, 0);
        }

        if (k < ctx->base_count) {
            push_hunk(ctx, l_anc, l_anc + 1, r_anc, r_anc + 1, 0, 0);
            b_cur = k + 1;
            l_cur = l_anc + 1;
            r_cur = r_anc + 1;
        }
    }
    return 0;
}

static int build_hunks_2way(merge_ctx_t *ctx) {
    int match_l[MAX_LINES];
    if (compute_lcs_map(ctx->local_lines, ctx->local_count,                  
                        ctx->remote_lines, ctx->remote_count, match_l) < 0) {
        return -1;
    }

    int l_cur = 0, r_cur = 0;
    for (int i = 0; i <= ctx->local_count; i++) {
        int is_anchor = (i == ctx->local_count) || (match_l[i] >= 0);        
        if (!is_anchor) continue;                                            
                                                                             
        int r_anc = (i < ctx->local_count) ? match_l[i] : ctx->remote_count; 
        if (l_cur < i || r_cur < r_anc) {                                    
            push_hunk(ctx, l_cur, i, r_cur, r_anc, 1, 0);                    
        }                                                                    
        if (i < ctx->local_count) {
            push_hunk(ctx, i, i + 1, r_anc, r_anc + 1, 0, 0);
            l_cur = i + 1;                                                   
        r_cur = r_anc + 1;
        }
    }
    return 0;                                                                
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
    return ctx->has_base ? build_hunks_3way(ctx) : build_hunks_2way(ctx);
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

int merge_ctx_auto_hunk(merge_ctx_t *ctx, int h_idx) {
    if (!ctx || h_idx < 0 || h_idx >= ctx->hunk_count) return 0;             
    merge_hunk_t *h = &ctx->hunks[h_idx];                                    
    if (h->applied) return 0;
    if (h->conflict) return 1;

    if (h->auto_from_remote) {
        for (int r = h->r_start; r < h->r_end; r++) {
            add_merged_line(ctx, ctx->remote_lines[r], h_idx);
        }
    } else {
        for (int l = h->l_start; l < h->l_end; l++) {
        add_merged_line(ctx, ctx->local_lines[l], h_idx);
        }
    }
    h->applied = 1;
    return 0;
}

void merge_ctx_resolve_hunk(merge_ctx_t *ctx, int h_idx, action_t act) {
    if (!ctx || h_idx < 0 || h_idx >= ctx->hunk_count) return;
    merge_hunk_t *h = &ctx->hunks[h_idx];
    if (h->applied) return;
                                                                             
    switch (act) {
        case ACCEPT_INCOMING:
            for (int r = h->r_start; r < h->r_end; r++) {
                add_merged_line(ctx, ctx->remote_lines[r], h_idx);
            }
            h->applied = 1;
        break;
        case REJECT_INCOMING:
            for (int l = h->l_start; l < h->l_end; l++) {
                add_merged_line(ctx, ctx->local_lines[l], h_idx);
            }
            h->applied = 1;
            break;
        case ACCEPT_BOTH:
            for (int l = h->l_start; l < h->l_end; l++) {
                add_merged_line(ctx, ctx->local_lines[l], h_idx);
            }
            for (int r = h->r_start; r < h->r_end; r++) {
                add_merged_line(ctx, ctx->remote_lines[r], h_idx);
            }
            h->applied = 1;
            break;
        default:
        break;
    }
}

int merge_ctx_revert_hunk(merge_ctx_t *ctx, int h_idx) {
    if (!ctx || h_idx < 0 || h_idx >= ctx->hunk_count || !ctx->hunks[h_idx].applied) {
        return -1;
    }

    int widx = 0;
    for (int read_idx = 0; read_idx < ctx->merged_count; read_idx++) {
        if (ctx->merged_source_hunk[read_idx] != h_idx) {
            if (widx != read_idx) {                    
                memcpy(ctx->merged_lines[widx], ctx->merged_lines[read_idx], MAX_LEN);
                ctx->merged_source_hunk[widx] = ctx->merged_source_hunk[read_idx];
            }
            widx++;
        }
    }
    ctx->merged_count = widx;
    ctx->hunks[h_idx].applied = 0;
    return 0;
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

int merge_auto(const char *base_path, const char *local_path,
               const char *remote_path, const char *out_path) {
    merge_ctx_t *ctx = calloc(1, sizeof(*ctx));
    if (!ctx) return -1;

    if (merge_ctx_load(ctx, base_path, local_path, remote_path) < 0) {
        free(ctx);
        return -1;
    }

    for (int h = 0; h < ctx->hunk_count; h++) {
        if (merge_ctx_auto_hunk(ctx, h) != 0) {
            free(ctx);
            return 1;
        }
    }

    int rc = merge_ctx_save(ctx, out_path);
    free(ctx);
    return (rc == 0) ? 0 : -1;
}
