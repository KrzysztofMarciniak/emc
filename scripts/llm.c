/* llm.c - OpenRouter chat and inline completion. needs curl and
 * $OPENROUTER_API_KEY. every request is a curl child process whose stdout
 * is read by the core (ed_proc_*), so the editor never blocks; stopping =
 * killing curl. the request body goes to curl through stdin (no temp file);
 * JSON is built and parsed with ed_jw_* / ed_json_*.
 *
 *   C-c q   ask (region or buffer as context)   answer streams into *llm*
 *   C-c C-c in *llm*: send what you wrote under the last "## you" line
 *   C-c c   complete at point now               ghost text after the cursor
 *   C-c l   toggle auto-complete (after a pause, EMC_LLM_AUTO=1 starts on)
 *   TAB / C-c y   accept the ghost text; any edit or move drops it
 *   M-x llm-stop llm-new llm-model llm-complete-model
 *
 *   env EMC_LLM_MODEL (chat), EMC_LLM_COMPLETE_MODEL, EMC_LLM_URL,
 *       EMC_LLM_DELAY (idle ticks of 100ms before auto-complete, default 4) */
/* ---------- setup ----------
 * 1. get a key at https://openrouter.ai/keys
 * 2. export it before starting emc (shell rc, or the daemon's environment):
 *        export OPENROUTER_API_KEY=sk-or-...
 *    a daemon only sees the env it was started with: restart it after
 *    changing any of these.
 * 3. optional, same way:
 *        export EMC_LLM_MODEL=anthropic/claude-sonnet-4.5     # chat
 *        export EMC_LLM_COMPLETE_MODEL=mistralai/codestral-2508   # ghost text
 *        export EMC_LLM_AUTO=1        # auto-complete on at startup
 *        export EMC_LLM_DELAY=4       # idle ticks (100ms) before auto-complete
 *        export EMC_LLM_URL=http://localhost:11434/v1/chat/completions
 *                                     # any OpenAI-compatible endpoint
 *    models can also be changed at runtime: M-x llm-model, llm-complete-model.
 * 4. curl must be installed.
 *
 * ---------- prompts: edit these ---------- */
#define PROMPT_CODE_COMPLETION                                              \
        "You complete code at <CURSOR>. Reply with only the exact text to " \
        "insert at "                                                        \
        "<CURSOR>: part of a line or several lines. No explanation, no "    \
        "markdown "                                                         \
        "fences, never repeat the code around the cursor."

#define PROMPT_CHAT                                                          \
        "You are a concise coding assistant inside a terminal text editor. " \
        "Plain text, short answers, code in fenced blocks."

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "emc.h"

#define LLMBUF "*llm*"
#define GTAG 7421
#define MAXHIST 12
#define CTX_MAX 16000
#define DEF_CHAT "anthropic/claude-sonnet-4.5"
#define DEF_COMP "mistralai/codestral-2508"

/* ---------- one curl request ---------- */

typedef struct Req Req;

struct Req {
        EdProc* proc; /* NULL when no request is running */
        int gen; /* bumps on stop and finish: late callbacks of an old run are
                    ignored */
        int got; /* some answer text arrived */
        EdSb *line, *text,
            *err;   /* current SSE line, the whole answer, raw error text */
        char* emsg; /* error message found in the stream */
        void (*chunk)(Req*, const char*);
        void (*done)(Req*);
};

static Req chat, comp;

typedef struct {
        Req* r;
        int gen;
} Run; /* the process's user data */

static void sb_reset(EdSb** s) {
        if (*s) ed_sb_free(*s);
        *s = ed_sb_new();
}

static void req_reset(Req* r) {
        sb_reset(&r->line);
        sb_reset(&r->text);
        sb_reset(&r->err);
        free(r->emsg);
        r->emsg = NULL;
        r->got  = 0;
}

static void req_stop(Req* r) {
        if (!r->proc) return;
        ed_proc_stop(r->proc);
        r->proc = NULL;
        r->gen++;
}

/* {"role": role, "content": text} as the next element of the open "messages"
 * array */
static void jmsg(EdJw* w, const char* role, const char* text) {
        ed_jw_obj(w);
        ed_jw_kstr(w, "role", role);
        ed_jw_kstr(w, "content", text);
        ed_jw_end(w);
}

static void data_err(Req* r, const char* raw) {
        ed_sb_s(r->err, raw);
        ed_sb_s(r->err, "\n");
}

/* one line of the event stream. "data: {json}" carries a delta; anything else
 * that is not a comment is part of an error body (curl printed an error page)
 */
static void handle_line(Req* r) {
        const char *p = ed_sb_str(r->line), *c, *e;
        char perr[120];
        EdJson* j;

        if (!*p || *p == ':') return;
        if (strncmp(p, "data:", 5)) {
                data_err(r, p);
                return;
        }
        p += 5;
        while (*p == ' ') p++;
        if (!strncmp(p, "[DONE]", 6)) return;
        j = ed_json_parse(p, -1, perr, sizeof perr);
        if (!j) {
                data_err(r, p);
                return;
        }
        e = ed_json_str(ed_json_path(j, "error.message"), NULL);
        if (!e)
                e = ed_json_str(ed_json_get(j, "error"),
                                NULL); /* some servers send a plain string */
        if (e && !r->emsg) r->emsg = strdup(e);
        c = ed_json_str(ed_json_path(j, "choices.0.delta.content"),
                        ""); /* null content: "" */
        if (c[0]) {
                r->got = 1;
                ed_sb_s(r->text, c);
                r->chunk(r, c);
        }
        ed_json_free(j);
}

static void req_feed(Req* r, int gen, const char* b, int n) {
        int i;
        for (i = 0; i < n; i++) {
                if (b[i] == '\n') {
                        handle_line(r);
                        sb_reset(&r->line);
                        if (r->gen != gen)
                                return; /* chunk() stopped the request */
                } else if (b[i] != '\r')
                        ed_sb_put(r->line, b + i, 1);
        }
}

static void on_data(EdProc* p, const char* b, int n) {
        Run* run = (Run*)ed_proc_user(p);
        if (run->gen == run->r->gen) req_feed(run->r, run->gen, b, n);
}

static void on_exit_cb(EdProc* p, int status) {
        Run* run = (Run*)ed_proc_user(p);
        Req* r   = run->r;

        (void)status;
        if (run->gen == r->gen) { /* not stopped or replaced meanwhile */
                if (ed_sb_len(r->line)) handle_line(r);
                r->proc = NULL;
                r->gen++;
                r->done(r);
        }
        free(run);
}

static int req_start(Req* r, const char* json, void (*chunk)(Req*, const char*),
                     void (*done)(Req*)) {
        static const char* script =
            "exec curl -sN --max-time 300 "
            "\"${EMC_LLM_URL:-https://openrouter.ai/api/v1/chat/completions}\""
            " -H \"Authorization: Bearer $OPENROUTER_API_KEY\" -H 'X-Title: "
            "emc'"
            " -H 'Content-Type: application/json' -d @-";
        const char* argv[4];
        EdProcOpts o;
        Run* run;

        if (!getenv("OPENROUTER_API_KEY")) {
                ed_msg("llm: OPENROUTER_API_KEY is not set");
                return 0;
        }
        req_stop(r);
        req_reset(r);
        argv[0]  = "sh";
        argv[1]  = "-c";
        argv[2]  = script;
        argv[3]  = NULL;
        run      = (Run*)malloc(sizeof *run);
        run->r   = r;
        run->gen = r->gen;
        memset(&o, 0, sizeof o);
        o.stdin_pipe = 1;
        o.timeout_ms =
            320000; /* curl has its own 300 s limit; this is the backstop */
        o.max_output = 16L * 1024 * 1024;
        o.on_data    = on_data;
        o.on_exit    = on_exit_cb;
        o.user       = run;
        r->chunk     = chunk;
        r->done      = done;
        r->proc      = ed_proc_start(argv, &o);
        if (!r->proc) {
                free(run);
                ed_msg("llm: cannot start curl");
                return 0;
        }
        ed_proc_write(r->proc, json,
                      (int)strlen(json)); /* the body goes through stdin */
        ed_proc_close_stdin(r->proc);
        return 1;
}

static void report_error(Req* r) {
        char t[300], perr[80], *c;
        const char* e = r->emsg;
        EdJson* j     = NULL;

        if (!e && ed_sb_len(r->err)) { /* a whole JSON error body, e.g.
                                          {"error":{"message":..}} */
                j = ed_json_parse(ed_sb_str(r->err), ed_sb_len(r->err), perr,
                                  sizeof perr);
                e = ed_json_str(ed_json_path(j, "error.message"), NULL);
                if (!e) e = ed_json_str(ed_json_get(j, "error"), NULL);
        }
        if (e)
                snprintf(t, sizeof t, "llm: %.280s", e);
        else if (ed_sb_len(r->err))
                snprintf(t, sizeof t, "llm: %.280s", ed_sb_str(r->err));
        else
                snprintf(t, sizeof t,
                         "llm: no response (curl installed? network? key?)");
        for (c = t; *c; c++)
                if (*c == '\n') *c = ' ';
        ed_msg(t);
        ed_json_free(j);
}

/* ---------- chat ---------- */

static struct {
        int user;
        char* t;
} hist[MAXHIST];

static int nh;
static char* pending_q;

static const char* chat_model(void) {
        const char* m = getenv("EMC_LLM_MODEL");
        return m && m[0] ? m : DEF_CHAT;
}

static void hist_push(int user, const char* t) {
        if (nh == MAXHIST) {
                free(hist[0].t);
                memmove(hist, hist + 1, sizeof hist[0] * (MAXHIST - 1));
                nh--;
        }
        hist[nh].user = user;
        hist[nh].t    = strdup(t);
        nh++;
}

static void chat_chunk(Req* r, const char* s) {
        (void)r;
        ed_buf_append(LLMBUF, s);
}

static void chat_done(Req* r) {
        if (r->got) {
                ed_buf_append(
                    LLMBUF, "\n\n## you\n"); /* type the reply here, C-c C-c */
                if (pending_q) {
                        hist_push(1, pending_q);
                        hist_push(0, ed_sb_str(r->text));
                }
                ed_msg("llm: done");
        } else {
                ed_buf_append(LLMBUF, "[no answer]\n\n");
                report_error(r);
        }
        free(pending_q);
        pending_q = NULL;
}

/* send q. from_buf: q was typed under "## you" in *llm* itself */
static void do_ask(const char* q, int from_buf) {
        EdSb* u = ed_sb_new();
        EdJw* w;
        char *t = NULL, *body;
        int i, y1, x1;

        if (chat.proc) {
                ed_msg("llm: still answering (M-x llm-stop)");
                ed_sb_free(u);
                return;
        }
        if (from_buf) {
                /* no file context: the conversation is the context */
        } else if (ed_mark_y() >= 0) {
                y1 = ed_mark_y();
                x1 = ed_mark_x();
                t  = ed_range(y1, x1, ed_y(), ed_x());
                ed_mark_clear();
        } else if (ed_file()[0] && ed_file()[strlen(ed_file()) - 1] != '/') {
                t = ed_text();
                if ((int)strlen(t) > CTX_MAX) {
                        free(t);
                        t = NULL;
                }
        }
        if (t && t[0]) {
                ed_sb_s(u, "File: ");
                ed_sb_s(u, ed_file()[0] ? ed_file() : ed_buf_cur());
                ed_sb_s(u, "\n```\n");
                ed_sb_s(u, t);
                ed_sb_s(u, "\n```\n\n");
        }
        free(t);
        ed_sb_s(u, q);
        w = ed_jw_new();
        ed_jw_obj(w);
        ed_jw_kstr(w, "model", chat_model());
        ed_jw_key(w, "stream");
        ed_jw_bool(w, 1);
        ed_jw_key(w, "messages");
        ed_jw_arr(w);
        jmsg(w, "system", PROMPT_CHAT);
        for (i = 0; i < nh; i++)
                jmsg(w, hist[i].user ? "user" : "assistant", hist[i].t);
        jmsg(w, "user", ed_sb_str(u));
        ed_jw_end(w);
        ed_jw_end(w);
        body = ed_jw_done(w);
        ed_sb_free(u);
        if (!body) {
                ed_msg("llm: could not build the request");
                return;
        }
        if (!from_buf) {
                ed_buf_append(LLMBUF, "## you\n");
                ed_buf_append(LLMBUF, q);
                ed_show(LLMBUF);
        }
        ed_buf_append(LLMBUF, "\n\n## llm\n");
        if (req_start(&chat, body, chat_chunk, chat_done)) {
                free(pending_q);
                pending_q = strdup(q);
                ed_msg("llm: asking...");
        }
        free(body);
}

static void ask(void) {
        char q[1024];
        if (ed_prompt("ask: ", q, sizeof q) && q[0]) do_ask(q, 0);
}

/* in *llm*: send everything under the last "## you" line */
static void send_buf(void) {
        EdSb* q = ed_sb_new();
        char* s;
        int y, i, n;
        const char* l;

        for (y = ed_lines() - 1; y >= 0; y--)
                if (!strncmp(ed_line(y), "## you", 6)) break;
        if (y < 0) {
                ed_msg("llm: no \"## you\" line (use C-c q)");
                ed_sb_free(q);
                return;
        }
        for (i = y + 1; i < ed_lines(); i++) {
                l = ed_line(i);
                if (!strncmp(l, "## llm", 6)) break;
                if (ed_sb_len(q)) ed_sb_s(q, "\n");
                ed_sb_s(q, l);
        }
        s = strdup(ed_sb_str(q));
        ed_sb_free(q);
        n = (int)strlen(s);
        while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == ' ')) s[--n] = 0;
        if (!n) {
                ed_msg("llm: write something under ## you first");
                free(s);
                return;
        }
        ed_goto(ed_lines() - 1, ed_line_len(ed_lines() - 1));
        do_ask(s, 1);
        free(s);
}

/* ---------- inline completion ---------- */

typedef struct {
        char buf[64];
        int mod, y, x;
} State;

static State anchor, last;
static int auto_on, quiet, fired, ghost_on;
static char* ghost_text;

static void cur_state(State* s) {
        snprintf(s->buf, sizeof s->buf, "%s", ed_buf_cur());
        s->mod = ed_modcount();
        s->y   = ed_y();
        s->x   = ed_x();
}

static int same(const State* a, const State* b) {
        return a->mod == b->mod && a->y == b->y && a->x == b->x &&
               !strcmp(a->buf, b->buf);
}

static void ghost_clear(void) {
        char cur[64];
        if (ghost_on) {
                if (strcmp(ed_buf_cur(),
                           anchor.buf)) { /* ghost lives in another buffer */
                        snprintf(cur, sizeof cur, "%s", ed_buf_cur());
                        if (ed_buf_exists(anchor.buf)) {
                                ed_buf_switch(anchor.buf);
                                ed_virt_clear(GTAG);
                                ed_buf_switch(cur);
                        }
                } else
                        ed_virt_clear(GTAG);
        }
        ghost_on = 0;
        free(ghost_text);
        ghost_text = NULL;
}

/* strip markdown fences a model may add; malloc'd */
static char* clean(const char* s) {
        const char* nl;
        char* r;
        int n;

        if (!strncmp(s, "```", 3)) {
                nl = strchr(s, '\n');
                s  = nl ? nl + 1 : s + strlen(s);
        }
        n = (int)strlen(s);
        while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == ' ')) n--;
        if (n >= 3 && !strncmp(s + n - 3, "```", 3)) n -= 3;
        r = (char*)malloc((size_t)n + 1);
        memcpy(r, s, (size_t)n);
        r[n] = 0;
        return r;
}

static void ghost_show(const char* raw) {
        char *t = clean(raw), d[64];
        int i, n = 0, cut = 0;

        for (i = 0; t[i] && n < 56; i++) {
                if (t[i] == '\n') {
                        cut = 1;
                        break;
                }
                d[n++] = t[i] == '\t' ? ' ' : t[i];
        }
        if (t[i] && !cut) cut = 1;
        if (cut) {
                d[n++] = '.';
                d[n++] = '.';
                d[n++] = '.';
        }
        d[n] = 0;
        free(ghost_text);
        ghost_text = t;
        if (ghost_on) ed_virt_clear(GTAG);
        if (n && t[0]) {
                ed_virt_add(GTAG, anchor.y, anchor.x, d, NULL);
                ghost_on = 1;
        } else
                ghost_on = 0;
}

static void comp_chunk(Req* r, const char* s) {
        State now;
        (void)s;
        cur_state(&now);
        if (!same(&now, &anchor)) {
                req_stop(r);
                return;
        } /* typed on: drop it */
        ghost_show(ed_sb_str(r->text));
}

static void comp_done(Req* r) {
        if (!r->got && (ed_sb_len(r->err) || r->emsg)) report_error(r);
}

static void comp_cancel(void) {
        req_stop(&comp);
        ghost_clear();
}

static void comp_fire(void) {
        EdSb* u = ed_sb_new();
        EdJw* w;
        char *pre, *suf, *body;
        int y = ed_y(), x = ed_x(), y0 = y > 80 ? y - 80 : 0, y1 = y + 25, pl,
            sl;
        const char* m = getenv("EMC_LLM_COMPLETE_MODEL");

        if (y1 >= ed_lines()) y1 = ed_lines() - 1;
        pre = ed_range(y0, 0, y, x);
        suf = ed_range(y, x, y1, ed_line_len(y1));
        pl  = (int)strlen(pre);
        sl  = (int)strlen(suf);
        if (pl > 4000) memmove(pre, pre + pl - 4000, 4001);
        if (sl > 1500) suf[1500] = 0;
        ed_sb_s(u, "File: ");
        ed_sb_s(u, ed_file()[0] ? ed_file() : ed_buf_cur());
        ed_sb_s(u, "\n");
        ed_sb_s(u, pre);
        ed_sb_s(u, "<CURSOR>");
        ed_sb_s(u, suf);
        free(pre);
        free(suf);
        w = ed_jw_new();
        ed_jw_obj(w);
        ed_jw_kstr(w, "model", m && m[0] ? m : DEF_COMP);
        ed_jw_key(w, "stream");
        ed_jw_bool(w, 1);
        ed_jw_kint(w, "max_tokens", 160);
        ed_jw_kint(w, "temperature", 0);
        ed_jw_key(w, "messages");
        ed_jw_arr(w);
        jmsg(w, "system", PROMPT_CODE_COMPLETION);
        jmsg(w, "user", ed_sb_str(u));
        ed_jw_end(w);
        ed_jw_end(w);
        body = ed_jw_done(w);
        ed_sb_free(u);
        ghost_clear();
        cur_state(&anchor);
        if (!body || !req_start(&comp, body, comp_chunk, comp_done))
                auto_on = 0;
        free(body);
}

static int usable(void) {
        const char* f = ed_file();
        return f[0] && f[strlen(f) - 1] != '/' && ed_lines() > 0 &&
               (ed_lines() > 1 || ed_line_len(0) > 0);
}

static void complete_now(void) {
        if (!usable()) {
                ed_msg("llm: no file buffer");
                return;
        }
        cur_state(&last);
        fired = 1;
        comp_fire();
        ed_msg("llm: completing...");
}

static void idle(void) {
        State now;
        static int delay;

        if (!delay) {
                const char* e = getenv("EMC_LLM_DELAY");
                delay         = e && atoi(e) > 0 ? atoi(e) : 4;
        }
        if (!ghost_on && !comp.proc && !auto_on) return;
        cur_state(&now);
        if (!same(&now, &last)) {
                last  = now;
                quiet = 0;
                fired = 0;
                if (ghost_on || comp.proc) comp_cancel();
                return;
        }
        if (!auto_on || fired || comp.proc || !usable()) return;
        if (++quiet >= delay) {
                fired = 1;
                comp_fire();
        }
}

static int accept_ghost(void) {
        State now;
        char* t;

        if (!ghost_on && !comp.proc) return 0;
        cur_state(&now);
        if (!same(&now, &anchor)) {
                comp_cancel();
                return 0;
        }
        if (comp.proc) {
                req_stop(&comp);
                ghost_show(ed_sb_str(comp.text));
        }
        if (!ghost_text || !ghost_text[0]) {
                comp_cancel();
                return 0;
        }
        t          = ghost_text;
        ghost_text = NULL;
        ed_virt_clear(GTAG);
        ghost_on = 0;
        ed_insert(t);
        free(t);
        cur_state(&last);
        fired = 1;
        return 1;
}

static void accept_cmd(void) {
        if (!accept_ghost()) ed_msg("llm: nothing to accept");
}

static void tab_key(void) {
        if (accept_ghost()) return;
        if (!ed_call("lsp-tab") && !ed_call("insert-tab")) ed_insert("\t");
}

/* ---------- commands ---------- */

static void toggle_auto(void) {
        auto_on = !auto_on;
        if (!auto_on) comp_cancel();
        ed_msg(auto_on ? "llm: auto-complete on" : "llm: auto-complete off");
}

static void stop(void) {
        req_stop(&chat);
        comp_cancel();
        free(pending_q);
        pending_q = NULL;
        ed_msg("llm: stopped");
}

static void new_chat(void) {
        while (nh > 0) free(hist[--nh].t);
        ed_buf_set(LLMBUF, "");
        ed_msg("llm: new conversation");
}

static void set_model(void) {
        char m[128];
        if (ed_prompt("chat model: ", m, sizeof m) && m[0]) {
                setenv("EMC_LLM_MODEL", m, 1);
                ed_msg("llm: chat model set");
        }
}

static void set_comp_model(void) {
        char m[128];
        if (ed_prompt("completion model: ", m, sizeof m) && m[0]) {
                setenv("EMC_LLM_COMPLETE_MODEL", m, 1);
                ed_msg("llm: completion model set");
        }
}

void init(void) {
        const char* e = getenv("EMC_LLM_AUTO");
        auto_on       = e && e[0] == '1';
        ed_bind(CC('q'), ask);
        ed_bind(CC('c'), complete_now);
        ed_bind(CC('l'), toggle_auto);
        ed_bind_buf(LLMBUF, CC(C('c')), send_buf);
        ed_defun("llm-send", send_buf);
        ed_bind(CC('y'), accept_cmd);
        ed_bind(C('i'), tab_key);
        ed_defun("llm-ask", ask);
        ed_defun("llm-complete", complete_now);
        ed_defun("llm-toggle-complete", toggle_auto);
        ed_defun("llm-accept", accept_cmd);
        ed_defun("llm-stop", stop);
        ed_defun("llm-new", new_chat);
        ed_defun("llm-model", set_model);
        ed_defun("llm-complete-model", set_comp_model);
        ed_idle(idle);
}
