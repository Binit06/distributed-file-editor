#include "weave/tuimerge.h"
#include "weave/merge.h"

#include <ncurses.h>
#include <stdio.h>
#include <stdlib.h>

static void draw_pane(WINDOW *win, const char *title, const merge_ctx_t *ctx,
                      int count, const char *(*getter)(const merge_ctx_t *, int),
                      int hl_start, int hl_end, int start_line) {
    int h, w;
    getmaxyx(win, h, w);

    int inner_w = w - 4;
    int visible_rows = h - 3;

    werase(win);
    box(win, 0, 0);
    mvwprintw(win, 0, 2, " %s ", title);

    for (int r = 0; r < visible_rows; r++) {
        int idx = start_line + r;
        if (idx >= count) {
            break;
        }

        int hl = (idx >= hl_start && idx < hl_end);

        if (hl) {
            wattron(win, A_REVERSE);
        }

        mvwprintw(win, r + 2, 2, "%.*s", inner_w, getter(ctx, idx));

        if (hl) {
            wattroff(win, A_REVERSE);
        }
    }

    wrefresh(win);
}

int tui_merge(const char *base_path, const char *local_path,
              const char *remote_path, const char *out_path) {
    merge_ctx_t *ctx = calloc(1, sizeof(*ctx));
    if (!ctx) {
        return -1;
    }

    if (merge_ctx_load(ctx, base_path, local_path, remote_path) < 0) {
        perror("merge_ctx_load");
        free(ctx);
        return -1;
    }

    initscr();
    cbreak();
    noecho();
    curs_set(0);

    refresh();

    int max_x, max_y;
    getmaxyx(stdscr, max_y, max_x);

    int pane_h = max_y - 1;
    int col_w = max_x / 3;
    int last_w = max_x - (col_w * 2);

    WINDOW *left_win = newwin(pane_h, col_w, 0, 0);
    WINDOW *middle_win = newwin(pane_h, col_w, 0, col_w);
    WINDOW *right_win = newwin(pane_h, last_w, 0, col_w * 2);

    int tot = ctx->hunk_count;
    int cur = 0;
    int sav = 0;

    while (1) {
        while (cur < tot && merge_ctx_auto_hunk(ctx, cur) == 0) {
            cur++;
        }

        int view_h = pane_h - 3;
        int ls = 0, le = 0, rs = 0, re = 0;
        int start_l = 0, start_r = 0;

        if (cur < tot) {
            const merge_hunk_t *h = &ctx->hunks[cur];

            ls = h->l_start;
            le = h->l_end;
            rs = h->r_start;
            re = h->r_end;

            start_l = (ls >= view_h / 2) ? (ls - view_h / 2) : 0;
            start_r = (rs >= view_h / 2) ? (rs - view_h / 2) : 0;
        }

        int m_cnt = ctx->merged_count;
        int start_out = (m_cnt >= view_h) ? (m_cnt - view_h) : 0;

        draw_pane(left_win, "Local", ctx, ctx->local_count,
                  merge_ctx_local_line, ls, le, start_l);

        draw_pane(middle_win, "Merged", ctx, ctx->merged_count,
                  merge_ctx_merged_line, -1, -1, start_out);

        draw_pane(right_win, "Remote", ctx, ctx->remote_count,
                  merge_ctx_remote_line, rs, re, start_r);

        move(max_y - 1, 0);
        clrtoeol();

        if (cur < tot) {
            mvprintw(max_y - 1, 1,
                     "Conflict L%d-%d vs R%d-%d | [1] Remote [2] Local "
                     "[3] Both [u] Revert [q] Quit",
                     ls + 1, (le > ls ? le : ls + 1),
                     rs + 1, (re > rs ? re : rs + 1));
        } else {
            mvprintw(max_y - 1, 1,
                     "All conflicts resolved! [s] Save to %s & quit "
                     "[u] Revert [q] Quit",
                     out_path);
        }

        refresh();

        int ch = getch();

        if (ch == 'q') {
            break;
        }

        if (ch == 'u') {
            int target = cur - 1;

            while (target >= 0 && !ctx->hunks[target].conflict) {
                target--;
            }

            if (target >= 0) {
                for (int i = cur - 1; i >= target; i--) {
                    merge_ctx_revert_hunk(ctx, i);
                }

                cur = target;
            }

            continue;
        }

        if (cur < tot) {
            if (ch == '1') {
                merge_ctx_resolve_hunk(ctx, cur, ACCEPT_INCOMING);
                cur++;
            } else if (ch == '2') {
                merge_ctx_resolve_hunk(ctx, cur, REJECT_INCOMING);
                cur++;
            } else if (ch == '3') {
                merge_ctx_resolve_hunk(ctx, cur, ACCEPT_BOTH);
                cur++;
            }
        } else if (ch == 's') {
            sav = (merge_ctx_save(ctx, out_path) == 0);
            break;
        }
    }

    delwin(left_win);
    delwin(middle_win);
    delwin(right_win);

    curs_set(1);
    endwin();

    free(ctx);

    return sav ? 0 : 1;
}
