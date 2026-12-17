#ifndef MERGE_H
#define MERGE_H

#define MAX_LINES 1024
#define MAX_LEN 512
#define MAX_HUNKS (MAX_LINES * 2 + 4)

typedef struct {
    int line;
    char diff;
} merge_defs;

typedef enum {
    ACCEPT_INCOMING,
    REJECT_INCOMING,
    ACCEPT_BOTH,
} action_t;

typedef struct {
    int l_start, l_end;
    int r_start, r_end;
    int conflict;
    int auto_from_remote;
    int applied;
} merge_hunk_t;

typedef struct {
    char base_lines[MAX_LINES][MAX_LEN];
    char local_lines[MAX_LINES][MAX_LEN];
    char remote_lines[MAX_LINES][MAX_LEN];
    char merged_lines[MAX_LINES][MAX_LEN];

    int base_count;
    int local_count;
    int remote_count;
    int merged_count;
    int has_base;

    merge_hunk_t hunks[MAX_HUNKS];
    int hunk_count;
    int merged_source_hunk[MAX_LINES*2];
} merge_ctx_t;

int  merge_ctx_load(merge_ctx_t *ctx, const char *base_path, const char *local_path, const char *remote_path);
int  merge_ctx_save(const merge_ctx_t *ctx, const char *out_path);

int merge_ctx_auto_hunk(merge_ctx_t *ctx, int h_idx);
void merge_ctx_resolve_hunk(merge_ctx_t *ctx, int h_idx, action_t act);
int merge_ctx_revert_hunk(merge_ctx_t *ctx, int h_idx);

const char *merge_ctx_local_line(const merge_ctx_t *ctx, int l);
const char *merge_ctx_remote_line(const merge_ctx_t *ctx, int l);
const char *merge_ctx_merged_line(const merge_ctx_t *ctx, int l);

// one shot merge
// 0 - cleanly merged and saved
// 1 - conflicts exist
// -1 - file I/O operations failed
int merge_auto(const char *base_path, const char *local_path,
               const char *remote_path, const char *out_path);
#endif
