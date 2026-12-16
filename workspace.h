#ifndef WORKSPACE_H
#define WORKSPACE_H

#include <stddef.h>
#include <stdint.h>

#define WEAVE_DIR ".weave"
#define WEAVE_BASE_DIR ".weave/base"
#define WEAVE_INCOMING_DIR ".weave/incoming"
#define WEAVE_STATE_FILE ".weave/state"
#define WEAVE_PID_FILE ".weave/daemon.pid"
#define WEAVE_LOG_FILE ".weave/daemon.log"

int weave_ws_init();
int weave_ws_find_root(char *root_out, size_t size); 
int weave_ws_is_initialized();

int weave_state_read(int *local_ver, int *consensus_ver);
int weave_state_write(int local_ver, int consensus_ver);

int weave_validate_relpath(const char *rel_path);
int weave_ensure_parent_dirs(const char *file_path);
int weave_copy_file(const char *src_path, const char *dest_path);
uint32_t weave_hash_file(const char *path, int *ok);

#endif
