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

int conflict_check(int l);
int is_mergeable(const char *path1, const char *path2);
void merge(int l);
void conflict_action(merge_defs *def);
int revert_line(int l);

int load_files(const char *path1, const char *path2);
int save_merged(const char *out);
int get_total_lines();
int get_local_count();
int get_remote_count();
int get_merged_count();
const char *get_local_line(int l);
const char *get_remote_line(int l);
const char *get_merged_line(int l);

#endif
