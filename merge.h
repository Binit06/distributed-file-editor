#ifndef MERGE_H
#define MERGE_H

#define MAX_LINES 1024
#define MAX_LEN 512

typedef struct {
    int line;
    char diff;
} merge_defs;

typedef enum {
    ACCEPT_INCOMING,
    REJECT_INCOMING,
    ACCEPT_BOTH,
} action;

typedef enum {
    STATE_UNMERGED = 0,
    STATE_MERGED_CLEAN,
    STATE_ACCEPT_INCOMING,
    STATE_REJECT_INCOMING,
    STATE_ACCEPT_BOTH
} line_state_t;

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
    line_state_t line_states[MAX_LINES];
    int merged_source_line[MAX_LINES*2];
} merge_ctx_t;

int  merge_ctx_load(merge_ctx_t *ctx, const char *base_path, const char *local_path, const char *remote_path);
int  merge_ctx_save(const merge_ctx_t *ctx, const char *out_path);

int merge_ctx_total_lines(const merge_ctx_t *ctx);
int merge_ctx_conflict_check(const merge_ctx_t *ctx, int l);
int merge_ctx_auto_line(merge_ctx_t *ctx, int l);
void merge_ctx_action(merge_ctx_t *ctx, const merge_defs *def);
int  merge_ctx_revert(merge_ctx_t *ctx, int l);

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
