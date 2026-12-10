/* config.c - reload the configuration while emc runs (M-x restart-config).
 *
 * "configuration" = the default scripts (entrypoint.c and what it loads) and
 * ~/.emc.c. a reload is a transaction:
 *   1. the registrations (keys, commands, idle/watch callbacks) are copied;
 *   2. every script registration is dropped and the defaults are loaded again;
 *   3. if the defaults fail (compile error, a crash or hang in an init) the
 *      copy is put back and nothing changed;
 *   4. otherwise the children of the old scripts are stopped, highlights and
 *      virtual text they made are cleared, and ~/.emc.c is loaded on top
 *      (its errors are reported but do not undo the defaults).
 * safe: defaults only, ~/.emc.c is skipped. the old scripts' code stays in
 * memory (never freed), so a rollback needs no recompiling. buffers, text,
 * windows and the undo history are never touched. */
#include "core.h"

typedef struct {
        Bind* binds;
        int nbinds;
        BBind* bb;
        int nbb;
        Cmd* cmds;
        int ncmds;
        Idle* idles;
        int nidle;
        Watch* watches;
        int nwatch;
} Saved;

static void* dup_arr(const void* p, int n, size_t size) {
        void* r = xrealloc(NULL, size * (size_t)(n ? n : 1));
        if (n) memcpy(r, p, size * (size_t)n);
        return r;
}

static void save_regs(Saved* s) {
        s->binds   = (Bind*)dup_arr(binds, nbinds, sizeof *binds);
        s->nbinds  = nbinds;
        s->bb      = (BBind*)dup_arr(bbinds, nbb, sizeof *bbinds);
        s->nbb     = nbb;
        s->cmds    = (Cmd*)dup_arr(cmds, ncmds, sizeof *cmds);
        s->ncmds   = ncmds;
        s->idles   = (Idle*)dup_arr(idles, nidle, sizeof *idles);
        s->nidle   = nidle;
        s->watches = (Watch*)dup_arr(watches, nwatch, sizeof *watches);
        s->nwatch  = nwatch;
}

static void restore_regs(Saved* s) {
        binds = (Bind*)vec_grow(binds, &capbinds, s->nbinds, sizeof *binds);
        memcpy(binds, s->binds, sizeof *binds * (size_t)s->nbinds);
        nbinds = s->nbinds;
        bbinds = (BBind*)vec_grow(bbinds, &capbb, s->nbb, sizeof *bbinds);
        memcpy(bbinds, s->bb, sizeof *bbinds * (size_t)s->nbb);
        nbb  = s->nbb;
        cmds = (Cmd*)vec_grow(cmds, &capcmds, s->ncmds, sizeof *cmds);
        memcpy(cmds, s->cmds, sizeof *cmds * (size_t)s->ncmds);
        ncmds = s->ncmds;
        idles = (Idle*)vec_grow(idles, &capidle, s->nidle, sizeof *idles);
        memcpy(idles, s->idles, sizeof *idles * (size_t)s->nidle);
        nidle = s->nidle;
        watches =
            (Watch*)vec_grow(watches, &capwatch, s->nwatch, sizeof *watches);
        memcpy(watches, s->watches, sizeof *watches * (size_t)s->nwatch);
        nwatch = s->nwatch;
}

static void free_saved(Saved* s) {
        free(s->binds);
        free(s->bb);
        free(s->cmds);
        free(s->idles);
        free(s->watches);
}

/* ~/.emc.c. 1 = loaded, or there is none */
int config_load_user(void) {
        const char* h = getenv("HOME");
        char p[512], *s;
        int ok = 1;

        if (!h) return 1;
        snprintf(p, sizeof p, "%s/.emc.c", h);
        s = read_all(p);
        if (!s) return 1;
        ok = run_src(s, "init", p);
        free(s);
        return ok;
}

int config_restart(int safe) {
        Saved sv;
        char why[512];
        int old_safe = safe_mode, epoch, ok, errs, user_ok = 1;

        save_regs(&sv);
        epoch = proc_next_epoch();
        if (buf_find("*startup-log*") >= 0) ed_buf_set("*startup-log*", "");
        owners_clear_all();
        safe_mode   = safe ? 1 : 0;
        load_errors = 0;
        ok          = ed_load("entrypoint.c");
        errs        = load_errors;
        if (!ok || errs) { /* the defaults did not load: put everything back */
                snprintf(why, sizeof why, "%s", msg);
                restore_regs(&sv);
                free_saved(&sv);
                safe_mode   = old_safe;
                need_redraw = 1;
                snprintf(msg, sizeof msg,
                         "restart failed, previous configuration kept (%.400s)",
                         why);
                return 0;
        }
        free_saved(&sv);
        if (!safe) user_ok = config_load_user();
        proc_stop_before(epoch); /* servers and shells of the old scripts */
        nspans = 0; /* highlights and virtual text came from scripts */
        nvirts = 0;
        ed_float_close_all();
        need_redraw = 1;
        if (!user_ok || (!safe && load_errors)) {
                snprintf(msg, sizeof msg,
                         "configuration reloaded; ~/.emc.c has errors (see "
                         "*startup-log*)");
        } else {
                snprintf(msg, sizeof msg,
                         safe ? "configuration reloaded (safe: defaults only)"
                              : "configuration reloaded");
        }
        return 1;
}
