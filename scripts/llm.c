/* llm.c - OpenRouter chat and inline completion. needs curl and
 * $OPENROUTER_API_KEY. every request is a curl child process whose stdout
 * is an ed_watch fd, so the editor never blocks; stopping = killing curl.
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
#define PROMPT_CODE_COMPLETION \
    "You complete code at <CURSOR>. Reply with only the exact text to insert at " \
    "<CURSOR>: part of a line or several lines. No explanation, no markdown " \
    "fences, never repeat the code around the cursor."

#define PROMPT_CHAT \
    "You are a concise coding assistant inside a terminal text editor. " \
    "Plain text, short answers, code in fenced blocks."

#include "emc.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <errno.h>
#include <sys/wait.h>

#define LLMBUF "*llm*"
#define GTAG 7421
#define MAXHIST 12
#define CTX_MAX 16000
#define DEF_CHAT "anthropic/claude-sonnet-4.5"
#define DEF_COMP "mistralai/codestral-2508"

typedef struct { char *b; int n, cap; } Sb;

static void sb_put(Sb *s, const char *p, int n)
{
    if (s->n + n + 1 > s->cap) {
        s->cap = (s->n + n + 1) * 2;
        s->b = realloc(s->b, s->cap);
    }
    memcpy(s->b + s->n, p, n);
    s->n += n;
    s->b[s->n] = 0;
}
static void sb_s(Sb *s, const char *p) { sb_put(s, p, (int)strlen(p)); }
static const char *sb_str(Sb *s) { return s->b ? s->b : ""; }
static void sb_free(Sb *s) { free(s->b); s->b = NULL; s->n = s->cap = 0; }

/* append p as a JSON string literal */
static void jstr(Sb *o, const char *p)
{
    char t[8];
    sb_s(o, "\"");
    for (; *p; p++) {
        unsigned char c = (unsigned char)*p;
        if (c == '"') sb_s(o, "\\\"");
        else if (c == '\\') sb_s(o, "\\\\");
        else if (c == '\n') sb_s(o, "\\n");
        else if (c == '\r') sb_s(o, "\\r");
        else if (c == '\t') sb_s(o, "\\t");
        else if (c < 32) { snprintf(t, sizeof t, "\\u%04x", c); sb_s(o, t); }
        else sb_put(o, p, 1);
    }
    sb_s(o, "\"");
}

static unsigned hex4(const char *p)
{
    unsigned v = 0;
    int i;
    for (i = 0; i < 4; i++) {
        char c = p[i];
        if (c >= '0' && c <= '9') v = v * 16 + (c - '0');
        else if (c >= 'a' && c <= 'f') v = v * 16 + (c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v = v * 16 + (c - 'A' + 10);
        else return '?';
    }
    return v;
}

static void utf8(Sb *o, unsigned u)
{
    char t[4];
    int n;
    if (u < 0x80) { t[0] = (char)u; n = 1; }
    else if (u < 0x800) { t[0] = 0xC0 | (u >> 6); t[1] = 0x80 | (u & 63); n = 2; }
    else if (u < 0x10000) { t[0] = 0xE0 | (u >> 12); t[1] = 0x80 | ((u >> 6) & 63); t[2] = 0x80 | (u & 63); n = 3; }
    else { t[0] = 0xF0 | (u >> 18); t[1] = 0x80 | ((u >> 12) & 63); t[2] = 0x80 | ((u >> 6) & 63); t[3] = 0x80 | (u & 63); n = 4; }
    sb_put(o, t, n);
}

/* decode a JSON string body (p is after the opening quote) into o */
static void unq(const char *p, Sb *o)
{
    unsigned u, lo;
    for (; *p && *p != '"'; p++) {
        if (*p != '\\') { sb_put(o, p, 1); continue; }
        p++;
        if (!*p) return;
        switch (*p) {
        case 'n': sb_s(o, "\n"); break;
        case 't': sb_s(o, "\t"); break;
        case 'r': break;
        case 'b': case 'f': break;
        case 'u':
            u = hex4(p + 1);
            p += 4;
            if (u >= 0xD800 && u < 0xDC00 && p[1] == '\\' && p[2] == 'u') {
                lo = hex4(p + 3);
                if (lo >= 0xDC00 && lo < 0xE000) { u = 0x10000 + ((u - 0xD800) << 10) + (lo - 0xDC00); p += 6; }
            }
            utf8(o, u);
            break;
        default: sb_put(o, p, 1);
        }
    }
}

/* ---------- one curl request ---------- */

typedef struct Req Req;
struct Req {
    int pid, fd, got;
    char body[64];
    Sb line, text, err;
    void (*chunk)(Req *, const char *);
};
static Req chat = { 0, -1 }, comp = { 0, -1 };

static void req_reset(Req *r)
{
    sb_free(&r->line); sb_free(&r->text); sb_free(&r->err);
    r->got = 0;
}

static void req_stop(Req *r)
{
    if (r->fd < 0) return;
    ed_unwatch(r->fd);
    close(r->fd);
    r->fd = -1;
    kill(r->pid, SIGKILL);
    waitpid(r->pid, NULL, 0);
    unlink(r->body);
}

static int req_start(Req *r, const char *json, void (*cb)(int), void (*chunk)(Req *, const char *))
{
    int out[2], f, dn;
    char cmd[512];

    if (!getenv("OPENROUTER_API_KEY")) { ed_msg("llm: OPENROUTER_API_KEY is not set"); return 0; }
    req_stop(r);
    req_reset(r);
    strcpy(r->body, "/tmp/emc-llm-XXXXXX");
    f = mkstemp(r->body);
    if (f < 0) { ed_msg("llm: cannot create temp file"); return 0; }
    if (write(f, json, strlen(json)) < 0) { close(f); unlink(r->body); ed_msg("llm: write failed"); return 0; }
    close(f);
    if (pipe(out) < 0) { unlink(r->body); ed_msg("llm: pipe failed"); return 0; }
    snprintf(cmd, sizeof cmd,
             "exec curl -sN --max-time 300 \"${EMC_LLM_URL:-https://openrouter.ai/api/v1/chat/completions}\""
             " -H \"Authorization: Bearer $OPENROUTER_API_KEY\" -H 'X-Title: emc'"
             " -H 'Content-Type: application/json' -d @\"$EMC_LLM_BODY\"");
    r->pid = fork();
    if (r->pid < 0) { close(out[0]); close(out[1]); unlink(r->body); ed_msg("llm: fork failed"); return 0; }
    if (r->pid == 0) {
        dn = open("/dev/null", O_RDWR);
        dup2(dn, 0);
        dup2(out[1], 1);
        dup2(dn, 2);
        close(out[0]); close(out[1]);
        setenv("EMC_LLM_BODY", r->body, 1);
        execl("/bin/sh", "sh", "-c", cmd, (char *)NULL);
        _exit(127);
    }
    close(out[1]);
    r->fd = out[0];
    r->chunk = chunk;
    fcntl(r->fd, F_SETFL, O_NONBLOCK);
    fcntl(r->fd, F_SETFD, FD_CLOEXEC);
    ed_watch(r->fd, cb);
    return 1;
}

static void handle_line(Req *r)
{
    const char *p = sb_str(&r->line), *c;
    Sb d = { 0 };

    if (!*p || *p == ':') return;
    if (strncmp(p, "data:", 5)) { sb_s(&r->err, p); sb_s(&r->err, "\n"); return; }
    p += 5;
    while (*p == ' ') p++;
    if (!strncmp(p, "[DONE]", 6)) return;
    c = strstr(p, "\"content\":");
    if (!c) {
        if (strstr(p, "\"error\"")) { sb_s(&r->err, p); sb_s(&r->err, "\n"); }
        return;
    }
    c += 10;
    while (*c == ' ') c++;
    if (*c != '"') return;                      /* null */
    unq(c + 1, &d);
    if (d.n) { r->got = 1; sb_put(&r->text, d.b, d.n); r->chunk(r, d.b); }
    sb_free(&d);
}

/* read what curl has; returns 1 when the request is over */
static int req_pump(Req *r)
{
    char b[4096];
    int n, i;

    for (;;) {
        n = (int)read(r->fd, b, sizeof b);
        if (n > 0) {
            for (i = 0; i < n; i++) {
                if (b[i] == '\n') { handle_line(r); r->line.n = 0; if (r->line.b) r->line.b[0] = 0; }
                else if (b[i] != '\r') sb_put(&r->line, b + i, 1);
            }
            if (r->fd < 0) return 0;            /* chunk() stopped us */
            continue;
        }
        if (n < 0 && (errno == EAGAIN || errno == EINTR)) return 0;
        break;
    }
    if (r->line.n) handle_line(r);
    ed_unwatch(r->fd);
    close(r->fd);
    r->fd = -1;
    waitpid(r->pid, NULL, 0);
    unlink(r->body);
    return 1;
}

static void report_error(Req *r)
{
    Sb m = { 0 };
    char t[300];
    const char *e = strstr(sb_str(&r->err), "\"message\":");
    if (e) {
        e += 10;
        while (*e == ' ') e++;
        if (*e == '"') unq(e + 1, &m);
    }
    if (m.n) snprintf(t, sizeof t, "llm: %.280s", m.b);
    else if (r->err.n) snprintf(t, sizeof t, "llm: %.280s", sb_str(&r->err));
    else snprintf(t, sizeof t, "llm: no response (curl installed? network? key?)");
    for (e = t; *e; e++) if (*e == '\n') *(char *)e = ' ';
    ed_msg(t);
    sb_free(&m);
}

/* ---------- chat ---------- */

static struct { int user; char *t; } hist[MAXHIST];
static int nh;
static char *pending_q;

static const char *chat_model(void)
{
    const char *m = getenv("EMC_LLM_MODEL");
    return m && m[0] ? m : DEF_CHAT;
}

static void hist_push(int user, const char *t)
{
    if (nh == MAXHIST) {
        free(hist[0].t);
        memmove(hist, hist + 1, sizeof hist[0] * (MAXHIST - 1));
        nh--;
    }
    hist[nh].user = user;
    hist[nh].t = strdup(t);
    nh++;
}

static void chat_chunk(Req *r, const char *s) { (void)r; ed_buf_append(LLMBUF, s); }

static void chat_cb(int fd)
{
    (void)fd;
    if (!req_pump(&chat)) return;
    if (chat.got) {
        ed_buf_append(LLMBUF, "\n\n## you\n");    /* type the reply here, C-c C-c */
        if (pending_q) { hist_push(1, pending_q); hist_push(0, sb_str(&chat.text)); }
        ed_msg("llm: done");
    } else {
        ed_buf_append(LLMBUF, "[no answer]\n\n");
        report_error(&chat);
    }
    free(pending_q);
    pending_q = NULL;
}

/* send q. from_buf: q was typed under "## you" in *llm* itself */
static void do_ask(const char *q, int from_buf)
{
    Sb o = { 0 }, u = { 0 };
    char *t = NULL;
    int i, y1, x1;

    if (chat.fd >= 0) { ed_msg("llm: still answering (M-x llm-stop)"); return; }
    if (from_buf) {
        /* no file context: the conversation is the context */
    } else if (ed_mark_y() >= 0) {
        y1 = ed_mark_y(); x1 = ed_mark_x();
        t = ed_range(y1, x1, ed_y(), ed_x());
        ed_mark_clear();
    } else if (ed_file()[0] && ed_file()[strlen(ed_file()) - 1] != '/') {
        t = ed_text();
        if ((int)strlen(t) > CTX_MAX) { free(t); t = NULL; }
    }
    if (t && t[0]) {
        sb_s(&u, "File: ");
        sb_s(&u, ed_file()[0] ? ed_file() : ed_buf_cur());
        sb_s(&u, "\n```\n");
        sb_s(&u, t);
        sb_s(&u, "\n```\n\n");
    }
    free(t);
    sb_s(&u, q);
    sb_s(&o, "{\"model\":");
    jstr(&o, chat_model());
    sb_s(&o, ",\"stream\":true,\"messages\":[{\"role\":\"system\",\"content\":");
    jstr(&o, PROMPT_CHAT);
    sb_s(&o, "}");
    for (i = 0; i < nh; i++) {
        sb_s(&o, hist[i].user ? ",{\"role\":\"user\",\"content\":" : ",{\"role\":\"assistant\",\"content\":");
        jstr(&o, hist[i].t);
        sb_s(&o, "}");
    }
    sb_s(&o, ",{\"role\":\"user\",\"content\":");
    jstr(&o, sb_str(&u));
    sb_s(&o, "}]}");
    if (!from_buf) {
        ed_buf_append(LLMBUF, "## you\n");
        ed_buf_append(LLMBUF, q);
        ed_show(LLMBUF);
    }
    ed_buf_append(LLMBUF, "\n\n## llm\n");
    if (req_start(&chat, sb_str(&o), chat_cb, chat_chunk)) {
        free(pending_q);
        pending_q = strdup(q);
        ed_msg("llm: asking...");
    }
    sb_free(&o); sb_free(&u);
}

static void ask(void)
{
    char q[1024];
    if (ed_prompt("ask: ", q, sizeof q) && q[0]) do_ask(q, 0);
}

/* in *llm*: send everything under the last "## you" line */
static void send_buf(void)
{
    Sb q = { 0 };
    int y, i;
    const char *l;

    for (y = ed_lines() - 1; y >= 0; y--)
        if (!strncmp(ed_line(y), "## you", 6)) break;
    if (y < 0) { ed_msg("llm: no \"## you\" line (use C-c q)"); return; }
    for (i = y + 1; i < ed_lines(); i++) {
        l = ed_line(i);
        if (!strncmp(l, "## llm", 6)) break;
        if (q.n) sb_s(&q, "\n");
        sb_s(&q, l);
    }
    while (q.n > 0 && (q.b[q.n - 1] == '\n' || q.b[q.n - 1] == ' ')) q.b[--q.n] = 0;
    if (!q.n) { ed_msg("llm: write something under ## you first"); return; }
    ed_goto(ed_lines() - 1, ed_line_len(ed_lines() - 1));
    do_ask(sb_str(&q), 1);
    sb_free(&q);
}

/* ---------- inline completion ---------- */

typedef struct { char buf[64]; int mod, y, x; } State;
static State anchor, last;
static int auto_on, quiet, fired, ghost_on;
static char *ghost_text;

static void cur_state(State *s)
{
    snprintf(s->buf, sizeof s->buf, "%s", ed_buf_cur());
    s->mod = ed_modcount(); s->y = ed_y(); s->x = ed_x();
}
static int same(const State *a, const State *b)
{
    return a->mod == b->mod && a->y == b->y && a->x == b->x && !strcmp(a->buf, b->buf);
}

static void ghost_clear(void)
{
    char cur[64];
    if (ghost_on) {
        if (strcmp(ed_buf_cur(), anchor.buf)) {     /* ghost lives in another buffer */
            snprintf(cur, sizeof cur, "%s", ed_buf_cur());
            if (ed_buf_exists(anchor.buf)) {
                ed_buf_switch(anchor.buf);
                ed_virt_clear(GTAG);
                ed_buf_switch(cur);
            }
        } else ed_virt_clear(GTAG);
    }
    ghost_on = 0;
    free(ghost_text);
    ghost_text = NULL;
}

/* strip markdown fences a model may add; malloc'd */
static char *clean(const char *s)
{
    Sb o = { 0 };
    const char *nl;
    int n;
    char *r;

    if (!strncmp(s, "```", 3)) {
        nl = strchr(s, '\n');
        s = nl ? nl + 1 : s + strlen(s);
    }
    sb_s(&o, s);
    n = o.n;
    while (n > 0 && (o.b[n - 1] == '\n' || o.b[n - 1] == ' ')) n--;
    if (n >= 3 && !strncmp(o.b + n - 3, "```", 3)) n -= 3;
    o.n = n;
    if (o.b) o.b[n] = 0;
    r = strdup(sb_str(&o));
    sb_free(&o);
    return r;
}

static void ghost_show(const char *raw)
{
    char *t = clean(raw), d[64];
    int i, n = 0, cut = 0;

    for (i = 0; t[i] && n < 56; i++) {
        if (t[i] == '\n') { cut = 1; break; }
        d[n++] = t[i] == '\t' ? ' ' : t[i];
    }
    if (t[i] && !cut) cut = 1;
    if (cut) { d[n++] = '.'; d[n++] = '.'; d[n++] = '.'; }
    d[n] = 0;
    free(ghost_text);
    ghost_text = t;
    if (ghost_on) ed_virt_clear(GTAG);
    if (n && t[0]) { ed_virt_add(GTAG, anchor.y, anchor.x, d, NULL); ghost_on = 1; }
    else ghost_on = 0;
}

static void comp_chunk(Req *r, const char *s)
{
    State now;
    (void)s;
    cur_state(&now);
    if (!same(&now, &anchor)) { req_stop(r); return; }  /* typed on: drop it */
    ghost_show(sb_str(&r->text));
}

static void comp_cb(int fd)
{
    (void)fd;
    if (!req_pump(&comp)) return;
    if (!comp.got && comp.err.n) report_error(&comp);
}

static void comp_cancel(void)
{
    req_stop(&comp);
    ghost_clear();
}

static void comp_fire(void)
{
    Sb o = { 0 }, u = { 0 };
    char *pre, *suf;
    int y = ed_y(), x = ed_x(), y0 = y > 80 ? y - 80 : 0, y1 = y + 25, pl, sl;
    const char *m = getenv("EMC_LLM_COMPLETE_MODEL");

    if (y1 >= ed_lines()) y1 = ed_lines() - 1;
    pre = ed_range(y0, 0, y, x);
    suf = ed_range(y, x, y1, ed_line_len(y1));
    pl = (int)strlen(pre); sl = (int)strlen(suf);
    if (pl > 4000) memmove(pre, pre + pl - 4000, 4001);
    if (sl > 1500) suf[1500] = 0;
    sb_s(&u, "File: ");
    sb_s(&u, ed_file()[0] ? ed_file() : ed_buf_cur());
    sb_s(&u, "\n");
    sb_s(&u, pre);
    sb_s(&u, "<CURSOR>");
    sb_s(&u, suf);
    free(pre); free(suf);
    sb_s(&o, "{\"model\":");
    jstr(&o, m && m[0] ? m : DEF_COMP);
    sb_s(&o, ",\"stream\":true,\"max_tokens\":160,\"temperature\":0,\"messages\":[{\"role\":\"system\",\"content\":");
    jstr(&o, PROMPT_CODE_COMPLETION);
    sb_s(&o, "},{\"role\":\"user\",\"content\":");
    jstr(&o, sb_str(&u));
    sb_s(&o, "}]}");
    ghost_clear();
    cur_state(&anchor);
    if (!req_start(&comp, sb_str(&o), comp_cb, comp_chunk)) auto_on = 0;
    sb_free(&o); sb_free(&u);
}

static int usable(void)
{
    const char *f = ed_file();
    return f[0] && f[strlen(f) - 1] != '/' && ed_lines() > 0 &&
           (ed_lines() > 1 || ed_line_len(0) > 0);
}

static void complete_now(void)
{
    if (!usable()) { ed_msg("llm: no file buffer"); return; }
    cur_state(&last);
    fired = 1;
    comp_fire();
    ed_msg("llm: completing...");
}

static void idle(void)
{
    State now;
    static int delay;

    if (!delay) {
        const char *e = getenv("EMC_LLM_DELAY");
        delay = e && atoi(e) > 0 ? atoi(e) : 4;
    }
    if (!ghost_on && comp.fd < 0 && !auto_on) return;
    cur_state(&now);
    if (!same(&now, &last)) {
        last = now;
        quiet = 0;
        fired = 0;
        if (ghost_on || comp.fd >= 0) comp_cancel();
        return;
    }
    if (!auto_on || fired || comp.fd >= 0 || !usable()) return;
    if (++quiet >= delay) { fired = 1; comp_fire(); }
}

static int accept_ghost(void)
{
    State now;
    char *t;

    if (!ghost_on && comp.fd < 0) return 0;
    cur_state(&now);
    if (!same(&now, &anchor)) { comp_cancel(); return 0; }
    if (comp.fd >= 0) { req_stop(&comp); ghost_show(sb_str(&comp.text)); }
    if (!ghost_text || !ghost_text[0]) { comp_cancel(); return 0; }
    t = ghost_text;
    ghost_text = NULL;
    ed_virt_clear(GTAG);
    ghost_on = 0;
    ed_insert(t);
    free(t);
    cur_state(&last);
    fired = 1;
    return 1;
}

static void accept_cmd(void) { if (!accept_ghost()) ed_msg("llm: nothing to accept"); }

static void tab_key(void)
{
    if (accept_ghost()) return;
    if (!ed_call("lsp-tab") && !ed_call("insert-tab")) ed_insert("\t");
}

/* ---------- commands ---------- */

static void toggle_auto(void)
{
    auto_on = !auto_on;
    if (!auto_on) comp_cancel();
    ed_msg(auto_on ? "llm: auto-complete on" : "llm: auto-complete off");
}

static void stop(void)
{
    req_stop(&chat);
    comp_cancel();
    free(pending_q);
    pending_q = NULL;
    ed_msg("llm: stopped");
}

static void new_chat(void)
{
    while (nh > 0) free(hist[--nh].t);
    ed_buf_set(LLMBUF, "");
    ed_msg("llm: new conversation");
}

static void set_model(void)
{
    char m[128];
    if (ed_prompt("chat model: ", m, sizeof m) && m[0]) { setenv("EMC_LLM_MODEL", m, 1); ed_msg("llm: chat model set"); }
}

static void set_comp_model(void)
{
    char m[128];
    if (ed_prompt("completion model: ", m, sizeof m) && m[0]) { setenv("EMC_LLM_COMPLETE_MODEL", m, 1); ed_msg("llm: completion model set"); }
}

void init(void)
{
    const char *e = getenv("EMC_LLM_AUTO");
    auto_on = e && e[0] == '1';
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
