/* search.c - forward regex search with live match highlights, stack storage,
 *            and styled floating-window feedback */
#include <regex.h>
#include <stdio.h>
#include <string.h>

#include "emc.h"

#define SEARCH_BUF "*search-float*"
#define HL_TAG 1
#define HL_SGR "4;31"

static char last[128];
static int float_id = -1;

static void close_search_float(void) {
        if (float_id >= 0) {
                ed_float_close(float_id);
                float_id = -1;
        }
}

/* Format a clean, padded multi-line card into stack buffer `out` */
static void format_card(char* out, size_t out_sz, const char* badge,
                        const char* headline, const char* detail,
                        const char* hint) {
        char line1[160];
        char line2[200];
        char line3[160];

        snprintf(line1, sizeof line1, " %s  %s ", badge ? badge : "",
                 headline ? headline : "");
        if (detail && detail[0]) {
                snprintf(line2, sizeof line2, "  %s ", detail);
        } else {
                line2[0] = '\0';
        }
        if (hint && hint[0]) {
                snprintf(line3, sizeof line3, "  [%s] ", hint);
        } else {
                line3[0] = '\0';
        }

        if (line2[0] && line3[0]) {
                snprintf(out, out_sz, "\n%s\n%s\n%s\n", line1, line2, line3);
        } else if (line2[0]) {
                snprintf(out, out_sz, "\n%s\n%s\n", line1, line2);
        } else if (line3[0]) {
                snprintf(out, out_sz, "\n%s\n%s\n", line1, line3);
        } else {
                snprintf(out, out_sz, "\n%s\n", line1);
        }
}

static void show_search_float(const char* title, const char* card_text,
                              int sticky) {
        int flags =
            ED_FLOAT_BORDER | ED_FLOAT_WRAP | (sticky ? ED_FLOAT_STICKY : 0);

        close_search_float();
        ed_buf_set(SEARCH_BUF, card_text);
        /* Passing h=0, w=0 lets the float box fit the formatted card text
         * cleanly */
        float_id = ed_float_open(SEARCH_BUF, ed_y() + 1, ed_x(), 0, 0, flags);
        if (float_id < 0) {
                float_id = ed_float_at_cursor(SEARCH_BUF, flags);
        }
        if (float_id >= 0 && title) {
                ed_float_title(float_id, title);
        }
}

static int highlight_all_matches(const regex_t* rx) {
        int total = 0;
        int n     = ed_lines();
        int y;

        ed_hl_clear(HL_TAG);

        for (y = 0; y < n; y++) {
                const char* l = ed_line(y);
                int off       = 0;
                regmatch_t m;

                if (!l) continue;

                while (regexec(rx, l + off, 1, &m, off ? REG_NOTBOL : 0) == 0) {
                        int start = off + (int)m.rm_so;
                        int end   = off + (int)m.rm_eo;

                        if (end > start) {
                                ed_hl_add(HL_TAG, y, start, end, HL_SGR);
                                total++;
                                off = end;
                        } else {
                                int step = ed_char_len(y, start);
                                if (step <= 0) step = 1;
                                off = start + step;
                        }
                }
        }

        return total;
}

static void search(void) {
        char input[128];
        char err[256];
        char detail[200];
        char card[512];
        regex_t rx;
        regmatch_t m;
        int i, n = ed_lines(), y, off, r, total_matches;
        const char* l;

        snprintf(input, sizeof input, "%s", last);
        if (!ed_prompt("search: ", input, sizeof input)) {
                close_search_float();
                return;
        }

        if (input[0]) {
                snprintf(last, sizeof last, "%s", input);
        }
        if (!last[0] || n <= 0) {
                ed_hl_clear(HL_TAG);
                close_search_float();
                return;
        }

        if (!ed_utf8_valid(last, -1)) {
                ed_hl_clear(HL_TAG);
                ed_msg("invalid utf-8");
                format_card(card, sizeof card, "ERR", "Invalid UTF-8 pattern",
                            "Check multi-byte sequences in query",
                            "C-g to dismiss");
                show_search_float(" regex ", card, 1);
                return;
        }

        r = regcomp(&rx, last, REG_EXTENDED);
        if (r) {
                ed_hl_clear(HL_TAG);
                regerror(r, &rx, err, sizeof err);
                ed_msg(err);
                format_card(card, sizeof card, "ERR", "Regex compile failed",
                            err, "C-g to dismiss");
                show_search_float(" regex ", card, 1);
                return;
        }

        total_matches = highlight_all_matches(&rx);

        for (i = 0; i < n; i++) {
                y   = (ed_y() + i) % n;
                off = i ? 0 : ed_x() + 1;
                l   = ed_line(y);

                if (off > (int)strlen(l)) continue;

                if (regexec(&rx, l + off, 1, &m, off ? REG_NOTBOL : 0) == 0) {
                        int match_x = off + (int)m.rm_so;
                        ed_goto(y, match_x);
                        snprintf(detail, sizeof detail,
                                 "pattern: /%s/   line %d, col %d", last, y + 1,
                                 ed_col(y, match_x) + 1);
                        format_card(card, sizeof card, "OK",
                                    total_matches == 1 ? "1 match highlighted"
                                                       : "matches highlighted",
                                    detail, "C-s again to repeat");
                        if (total_matches != 1) {
                                snprintf(detail, sizeof detail,
                                         "%d total matches · /%s/ · L%d:C%d",
                                         total_matches, last, y + 1,
                                         ed_col(y, match_x) + 1);
                                format_card(card, sizeof card, "OK",
                                            "Search match", detail,
                                            "C-s again to repeat");
                        }
                        show_search_float(" search ", card, 0);
                        regfree(&rx);
                        return;
                }
        }

        regfree(&rx);
        ed_msg("not found");
        snprintf(detail, sizeof detail, "no match for /%s/", last);
        format_card(card, sizeof card, "--", "Not found", detail,
                    "next key closes");
        show_search_float(" search ", card, 0);
}

static void clear_search_hl(void) {
        ed_hl_clear(HL_TAG);
        close_search_float();
}

void init(void) {
        ed_bind(C('s'), search);
        ed_defun("search-forward", search);
        ed_defun("search-clear-highlights", clear_search_hl);
}
