#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "emc.h"

#define URL_POSIX                                                   \
        "https://mirrors.edge.kernel.org/pub/linux/docs/man-pages/" \
        "man-pages-posix/man-pages-posix-2017-a.tar.gz"
#define URL_LINUX \
        "https://kernel.org/pub/linux/docs/man-pages/man-pages-6.20.tar.gz"

typedef struct {
        char ft_root[4096];
        char work_dir[4096];
        char status_msg[512];
        int step;
        int converted;
        int skipped;
        int failed;
        EdProc* proc;
        int busy;
} ManState;

static ManState st;

static void start_download_step(void);

static int ensure_dir_p(const char* path) {
        char tmp[4096];
        size_t len, i;

        if (!path || !path[0]) return -1;
        snprintf(tmp, sizeof(tmp), "%s", path);
        len = strlen(tmp);
        while (len > 1 && tmp[len - 1] == '/') {
                tmp[--len] = '\0';
        }

        for (i = 1; i < len; i++) {
                if (tmp[i] == '/') {
                        tmp[i] = '\0';
                        if (mkdir(tmp, 0755) != 0 && errno != EEXIST) {
                                return -1;
                        }
                        tmp[i] = '/';
                }
        }
        if (mkdir(tmp, 0755) != 0 && errno != EEXIST) {
                return -1;
        }
        return 0;
}

static void shell_quote_single(const char* src, char* dst, size_t dst_sz) {
        size_t j = 0;
        const char* p;

        if (dst_sz == 0) return;
        dst[j++] = '\'';
        for (p = src; *p && j + 5 < dst_sz; p++) {
                if (*p == '\'') {
                        memcpy(dst + j, "'\\''", 4);
                        j += 4;
                } else {
                        dst[j++] = *p;
                }
        }
        dst[j++] = '\'';
        dst[j]   = '\0';
}

static int ends_with_c_or_h(const char* name) {
        size_t len;
        if (!name) return 0;
        len = strlen(name);
        if (len >= 2 && (strcmp(name + len - 2, ".c") == 0 ||
                         strcmp(name + len - 2, ".h") == 0)) {
                return 1;
        }
        return 0;
}

static void sanitize_node_name(const char* raw, char* out, size_t out_sz) {
        size_t i = 0, j = 0;

        if (out_sz == 0) return;
        while (raw[i] && j + 1 < out_sz) {
                unsigned char c = (unsigned char)raw[i++];
                if (isalnum(c) || c == '_' || c == '-') {
                        out[j++] = (char)c;
                } else {
                        out[j++] = '_';
                }
        }
        while (j > 0 && out[j - 1] == '_') {
                j--;
        }
        if (j == 0 || ends_with_c_or_h(out)) {
                snprintf(out, out_sz, "page");
                return;
        }
        out[j] = '\0';
}

static char* read_entire_file(const char* path, size_t* out_len) {
        FILE* fp = fopen(path, "rb");
        long sz;
        char* buf;
        size_t nread;

        if (!fp) return NULL;
        if (fseek(fp, 0, SEEK_END) != 0) {
                fclose(fp);
                return NULL;
        }
        sz = ftell(fp);
        if (sz < 0) {
                fclose(fp);
                return NULL;
        }
        rewind(fp);

        buf = (char*)malloc((size_t)sz + 1);
        if (!buf) {
                fclose(fp);
                return NULL;
        }
        nread      = fread(buf, 1, (size_t)sz, fp);
        buf[nread] = '\0';
        fclose(fp);
        if (out_len) *out_len = nread;
        return buf;
}

/* Strip groff/mandoc macros and escapes into plain text without markdown. */
static char* clean_man_text(const char* raw) {
        size_t cap, out_len = 0;
        char* out;
        const char* p  = raw;
        int at_bol     = 1;
        int prev_blank = 0;

        if (!raw) return NULL;
        cap = strlen(raw) * 2 + 64;
        out = (char*)malloc(cap);
        if (!out) return NULL;

        while (*p) {
                if (at_bol) {
                        while (*p == ' ' || *p == '\t') p++;
                        if (*p == '.' || *p == '\'') {
                                if (p[0] == '\\' && p[1] == '"') {
                                        while (*p && *p != '\n') p++;
                                        if (*p == '\n') p++;
                                        continue;
                                }
                                if (strncmp(p, ".nf", 3) == 0 ||
                                    strncmp(p, ".fi", 3) == 0 ||
                                    strncmp(p, ".P", 2) == 0 ||
                                    strncmp(p, ".PP", 3) == 0 ||
                                    strncmp(p, ".LP", 3) == 0 ||
                                    strncmp(p, ".br", 3) == 0 ||
                                    strncmp(p, ".RS", 3) == 0 ||
                                    strncmp(p, ".RE", 3) == 0 ||
                                    strncmp(p, ".PD", 3) == 0 ||
                                    strncmp(p, ".sp", 3) == 0) {
                                        while (*p && *p != '\n') p++;
                                        if (*p == '\n') p++;
                                        if (!prev_blank && out_len > 0 &&
                                            out[out_len - 1] != '\n') {
                                                out[out_len++] = '\n';
                                        }
                                        if (!prev_blank && out_len + 1 < cap) {
                                                out[out_len++] = '\n';
                                                prev_blank     = 1;
                                        }
                                        at_bol = 1;
                                        continue;
                                }
                                if (strncmp(p, ".SH ", 4) == 0 ||
                                    strncmp(p, ".SS ", 4) == 0) {
                                        p += 4;
                                        while (*p == ' ') p++;
                                        if (!prev_blank && out_len > 0 &&
                                            out[out_len - 1] != '\n') {
                                                out[out_len++] = '\n';
                                        }
                                        while (*p && *p != '\n') {
                                                if (*p == '"') {
                                                        p++;
                                                        continue;
                                                }
                                                if (*p == '\\' &&
                                                    (p[1] == '-' ||
                                                     p[1] == 'e')) {
                                                        out[out_len++] =
                                                            (p[1] == '-')
                                                                ? '-'
                                                                : '\\';
                                                        p += 2;
                                                        continue;
                                                }
                                                out[out_len++] = *p++;
                                        }
                                        if (*p == '\n') p++;
                                        out[out_len++] = '\n';
                                        prev_blank     = 0;
                                        at_bol         = 1;
                                        continue;
                                }
                                if (p[0] == '.' &&
                                    isalpha((unsigned char)p[1]) &&
                                    isalpha((unsigned char)p[2]) &&
                                    (p[3] == ' ' || p[3] == '\n' ||
                                     p[3] == '\0')) {
                                        p += 3;
                                        while (*p == ' ') p++;
                                        while (*p && *p != '\n') {
                                                if (*p == '"') {
                                                        p++;
                                                        continue;
                                                }
                                                if (*p == '\\') {
                                                        if (p[1] == '-') {
                                                                out[out_len++] =
                                                                    '-';
                                                                p += 2;
                                                                continue;
                                                        }
                                                        if (p[1] == '~') {
                                                                out[out_len++] =
                                                                    ' ';
                                                                p += 2;
                                                                continue;
                                                        }
                                                        if (p[1] == 'f' &&
                                                            p[2]) {
                                                                p += 3;
                                                                continue;
                                                        }
                                                        if (p[1] == '&' ||
                                                            p[1] == '^' ||
                                                            p[1] == '0') {
                                                                p += 2;
                                                                continue;
                                                        }
                                                        if (p[1] == '[') {
                                                                const char* rb =
                                                                    strchr(
                                                                        p + 2,
                                                                        ']');
                                                                if (rb) {
                                                                        p = rb +
                                                                            1;
                                                                        continue;
                                                                }
                                                        }
                                                        out[out_len++] = *p++;
                                                        continue;
                                                }
                                                out[out_len++] = *p++;
                                        }
                                        if (*p == '\n') p++;
                                        out[out_len++] = '\n';
                                        prev_blank     = 0;
                                        at_bol         = 1;
                                        continue;
                                }
                                while (*p && *p != '\n') p++;
                                if (*p == '\n') p++;
                                at_bol = 1;
                                continue;
                        }
                        at_bol = 0;
                }

                if (*p == '\n') {
                        if (out_len > 0 && out[out_len - 1] == '\n') {
                                if (!prev_blank) {
                                        out[out_len++] = '\n';
                                        prev_blank     = 1;
                                }
                        } else {
                                out[out_len++] = '\n';
                                prev_blank     = 0;
                        }
                        p++;
                        at_bol = 1;
                        continue;
                }

                if (*p == '\\') {
                        if (p[1] == '\\' || p[1] == '-') {
                                out[out_len++] = (p[1] == '-') ? '-' : '\\';
                                p += 2;
                                prev_blank = 0;
                                continue;
                        }
                        if (p[1] == '~') {
                                out[out_len++] = ' ';
                                p += 2;
                                prev_blank = 0;
                                continue;
                        }
                        if (p[1] == 'f' && p[2]) {
                                p += 3;
                                continue;
                        }
                        if (p[1] == '&' || p[1] == '^' || p[1] == '0' ||
                            p[1] == '|' || p[1] == 'c') {
                                p += 2;
                                continue;
                        }
                        if (p[1] == '(' && p[2] && p[3]) {
                                if (strcmp(p + 1, "(lq") == 0 ||
                                    strcmp(p + 1, "(rq") == 0) {
                                        out[out_len++] = '"';
                                } else if (strcmp(p + 1, "(em") == 0 ||
                                           strcmp(p + 1, "(en") == 0) {
                                        out[out_len++] = '-';
                                }
                                p += 4;
                                prev_blank = 0;
                                continue;
                        }
                        if (p[1] == '[') {
                                const char* rb = strchr(p + 2, ']');
                                if (rb) {
                                        p = rb + 1;
                                        continue;
                                }
                        }
                        p++;
                        continue;
                }

                out[out_len++] = *p++;
                prev_blank     = 0;
        }

        out[out_len] = '\0';
        return out;
}

static void write_ft_file(const char* dst_file, const char* title,
                          const char* tags, const char* body) {
        FILE* fp;
        if (ends_with_c_or_h(dst_file)) return;
        fp = fopen(dst_file, "wb");
        if (!fp) return;

        fprintf(fp, "title: %s\n", title ? title : "untitled");
        fprintf(fp, "state:\n");
        fprintf(fp, "tags: %s\n", tags ? tags : "");
        fprintf(fp, "\n");
        if (body && body[0]) {
                fputs(body, fp);
                if (body[strlen(body) - 1] != '\n') {
                        fputc('\n', fp);
                }
        }
        fclose(fp);
}

static void render_page_text(const char* src_path, char* tmp_txt, size_t tmp_sz,
                             char** out_text) {
        char q_src[4200];
        char q_tmp[4200];
        char cmd[8600];
        char* raw = NULL;
        int rc;

        (void)tmp_sz;
        *out_text = NULL;
        shell_quote_single(src_path, q_src, sizeof(q_src));
        shell_quote_single(tmp_txt, q_tmp, sizeof(q_tmp));

        snprintf(cmd, sizeof(cmd),
                 "if command -v mandoc >/dev/null 2>&1; then "
                 "  mandoc -T ascii %s 2>/dev/null | col -b > %s; "
                 "elif command -v groff >/dev/null 2>&1; then "
                 "  groff -man -Tascii %s 2>/dev/null | col -b > %s; "
                 "else "
                 "  exit 1; "
                 "fi",
                 q_src, q_tmp, q_src, q_tmp);

        rc = system(cmd);
        if (rc == 0) {
                *out_text = read_entire_file(tmp_txt, NULL);
                unlink(tmp_txt);
                if (*out_text && (*out_text)[0] != '\0') {
                        return;
                }
                free(*out_text);
                *out_text = NULL;
        }

        unlink(tmp_txt);
        raw = read_entire_file(src_path, NULL);
        if (raw) {
                *out_text = clean_man_text(raw);
                free(raw);
        }
}

static void convert_section_dir(const char* sec_src_dir, const char* sec_name,
                                const char* ft_man_dir, const char* tmp_txt) {
        DIR* d = opendir(sec_src_dir);
        struct dirent* ent;
        char ft_sec_dir[4800];
        int count = 0;

        if (!d) return;
        snprintf(ft_sec_dir, sizeof(ft_sec_dir), "%s/%s", ft_man_dir, sec_name);

        while ((ent = readdir(d)) != NULL) {
                char entry_path[4600];
                struct stat st_entry;
                char base_node[512];
                char dst_path[5000];
                char* body = NULL;
                char tags[256];
                const char* dot;

                if (strcmp(ent->d_name, ".") == 0 ||
                    strcmp(ent->d_name, "..") == 0) {
                        continue;
                }

                snprintf(entry_path, sizeof(entry_path), "%s/%s", sec_src_dir,
                         ent->d_name);
                if (stat(entry_path, &st_entry) != 0 ||
                    !S_ISREG(st_entry.st_mode)) {
                        continue;
                }

                snprintf(base_node, sizeof(base_node), "%s", ent->d_name);
                dot = strrchr(base_node, '.');
                if (dot &&
                    (strcmp(dot, ".gz") == 0 || strcmp(dot, ".xz") == 0)) {
                        base_node[dot - base_node] = '\0';
                        dot                        = strrchr(base_node, '.');
                }
                if (dot) {
                        base_node[dot - base_node] = '\0';
                }

                sanitize_node_name(base_node, base_node, sizeof(base_node));
                render_page_text(entry_path, (char*)tmp_txt, 4600, &body);
                if (body) {
                        if (count == 0 && ensure_dir_p(ft_sec_dir) != 0) {
                                free(body);
                                st.skipped++;
                                continue;
                        }
                        snprintf(dst_path, sizeof(dst_path), "%s/%s",
                                 ft_sec_dir, base_node);
                        snprintf(tags, sizeof(tags), "man %s", sec_name);
                        write_ft_file(dst_path, base_node, tags, body);
                        count++;
                        st.converted++;
                        free(body);
                } else {
                        st.skipped++;
                }
        }
        closedir(d);

        if (count > 0) {
                char idx_path[5000];
                char idx_body[512];
                char tags[256];
                snprintf(idx_path, sizeof(idx_path), "%s/index", ft_sec_dir);
                snprintf(tags, sizeof(tags), "man %s", sec_name);
                snprintf(idx_body, sizeof(idx_body),
                         "Section %s manual pages (%d nodes).\n", sec_name,
                         count);
                write_ft_file(idx_path, sec_name, tags, idx_body);
        }
}

static void scan_extracted_tree(const char* root_extract,
                                const char* ft_man_dir, const char* tmp_txt) {
        DIR* top = opendir(root_extract);
        struct dirent* ent;

        if (!top) return;

        while ((ent = readdir(top)) != NULL) {
                char pkg_dir[4400];
                struct stat st_pkg;
                DIR* sub;
                struct dirent* sub_ent;

                if (strcmp(ent->d_name, ".") == 0 ||
                    strcmp(ent->d_name, "..") == 0) {
                        continue;
                }
                snprintf(pkg_dir, sizeof(pkg_dir), "%s/%s", root_extract,
                         ent->d_name);
                if (stat(pkg_dir, &st_pkg) != 0 || !S_ISDIR(st_pkg.st_mode)) {
                        continue;
                }

                sub = opendir(pkg_dir);
                if (!sub) continue;

                while ((sub_ent = readdir(sub)) != NULL) {
                        char sec_path[4600];
                        struct stat st_sec;

                        if (strcmp(sub_ent->d_name, ".") == 0 ||
                            strcmp(sub_ent->d_name, "..") == 0) {
                                continue;
                        }
                        if (strncmp(sub_ent->d_name, "man", 3) != 0 ||
                            strcmp(sub_ent->d_name, "man") == 0) {
                                continue;
                        }
                        snprintf(sec_path, sizeof(sec_path), "%s/%s", pkg_dir,
                                 sub_ent->d_name);
                        if (stat(sec_path, &st_sec) != 0 ||
                            !S_ISDIR(st_sec.st_mode)) {
                                continue;
                        }

                        convert_section_dir(sec_path, sub_ent->d_name,
                                            ft_man_dir, tmp_txt);
                }
                closedir(sub);
        }
        closedir(top);
}

static void worker_process_ft(void* arg) {
        char man_dir[4300];
        char extract_dir[4300];
        char tmp_txt[4600];
        char q_extract[4400];
        char q_a1[4400];
        char q_a2[4400];
        char cmd[13600];
        char a1[4300], a2[4300];
        int rc;

        (void)arg;
        st.converted = 0;
        st.skipped   = 0;
        st.failed    = 0;

        snprintf(man_dir, sizeof(man_dir), "%s/man", st.ft_root);
        if (ensure_dir_p(man_dir) != 0) {
                st.failed = 1;
                snprintf(st.status_msg, sizeof(st.status_msg),
                         "ft-man: cannot create %s", man_dir);
                return;
        }

        snprintf(extract_dir, sizeof(extract_dir), "%s/extracted", st.work_dir);
        if (ensure_dir_p(extract_dir) != 0) {
                st.failed = 1;
                snprintf(st.status_msg, sizeof(st.status_msg),
                         "ft-man: cannot create extract dir");
                return;
        }

        snprintf(a1, sizeof(a1), "%s/man-pages-posix-2017-a.tar.gz",
                 st.work_dir);
        snprintf(a2, sizeof(a2), "%s/man-pages-6.20.tar.gz", st.work_dir);
        shell_quote_single(extract_dir, q_extract, sizeof(q_extract));
        shell_quote_single(a1, q_a1, sizeof(q_a1));
        shell_quote_single(a2, q_a2, sizeof(q_a2));

        snprintf(cmd, sizeof(cmd), "tar -xzf %s -C %s && tar -xzf %s -C %s",
                 q_a1, q_extract, q_a2, q_extract);
        rc = system(cmd);
        if (rc != 0) {
                st.failed = 1;
                snprintf(st.status_msg, sizeof(st.status_msg),
                         "ft-man: tar extraction failed (rc=%d)", rc);
                return;
        }

        snprintf(tmp_txt, sizeof(tmp_txt), "%s/rendered_page.txt", st.work_dir);
        scan_extracted_tree(extract_dir, man_dir, tmp_txt);

        {
                char man_idx[4500];
                char man_body[512];
                snprintf(man_idx, sizeof(man_idx), "%s/index", man_dir);
                snprintf(man_body, sizeof(man_body),
                         "Linux man-pages 6.20 and POSIX 2017-a under man/.\n"
                         "Pages converted: %d (skipped: %d).\n",
                         st.converted, st.skipped);
                write_ft_file(man_idx, "Man Pages", "man", man_body);
        }

        snprintf(st.status_msg, sizeof(st.status_msg),
                 "ft-man: converted %d pages into %s", st.converted, man_dir);
}

static void done_process_ft(void* arg) {
        (void)arg;
        st.busy = 0;
        ed_msg(st.status_msg);
}

static void on_dl_exit(void* user, int code, int sig) {
        ManState* ctx = (ManState*)user;
        (void)ctx;
        (void)sig;

        st.proc = NULL;
        if (code != 0) {
                st.busy = 0;
                snprintf(st.status_msg, sizeof(st.status_msg),
                         "ft-man: download step %d failed (exit %d)", st.step,
                         code);
                ed_msg(st.status_msg);
                return;
        }

        st.step++;
        if (st.step <= 2) {
                start_download_step();
        } else {
                ed_msg("ft-man: extracting archives and building FT nodes...");
                if (!ed_thread(worker_process_ft, NULL, done_process_ft)) {
                        st.busy = 0;
                        ed_msg("ft-man: failed to start worker thread");
                }
        }
}

static void start_download_step(void) {
        const char* url   = (st.step == 1) ? URL_POSIX : URL_LINUX;
        const char* fname = (st.step == 1) ? "man-pages-posix-2017-a.tar.gz"
                                           : "man-pages-6.20.tar.gz";
        char archive_path[4300];
        char q_dir[4200], q_out[4400], q_url[512];
        char cmd[9600];
        const char* argv[4];
        EdProcOpts opts;

        if (ensure_dir_p(st.work_dir) != 0) {
                st.busy = 0;
                ed_msg("ft-man: cannot create temporary work directory");
                return;
        }

        snprintf(archive_path, sizeof(archive_path), "%s/%s", st.work_dir,
                 fname);
        shell_quote_single(st.work_dir, q_dir, sizeof(q_dir));
        shell_quote_single(archive_path, q_out, sizeof(q_out));
        shell_quote_single(url, q_url, sizeof(q_url));

        snprintf(cmd, sizeof(cmd), "mkdir -p %s && curl -fL -sS -o %s %s",
                 q_dir, q_out, q_url);

        memset(&opts, 0, sizeof(opts));
        opts.merge_stderr = 1;
        opts.user         = &st;
        opts.on_exit      = (void*)on_dl_exit;

        argv[0] = "/bin/sh";
        argv[1] = "-c";
        argv[2] = cmd;
        argv[3] = NULL;

        snprintf(st.status_msg, sizeof(st.status_msg),
                 "ft-man: downloading %s (%d/2)...", fname, st.step);
        ed_msg(st.status_msg);

        st.proc = ed_proc_start(argv, &opts);
        if (!st.proc) {
                st.busy = 0;
                ed_msg("ft-man: failed to start curl");
        }
}

static void get_default_ft_root(char* out, size_t out_sz) {
        const char* env_root = getenv("FT_ROOT");
        if (env_root && env_root[0]) {
                snprintf(out, out_sz, "%s", env_root);
        } else {
                snprintf(out, out_sz, "~/notes");
        }
}

static void import_man_pages_to_ft(void) {
        char def_root[256];
        char input[256];
        char expanded[4096];
        char abs_root[4096];

        if (st.busy || st.proc) {
                ed_msg("ft-man: import already in progress");
                return;
        }

        get_default_ft_root(def_root, sizeof(def_root));
        snprintf(input, sizeof(input), "%s", def_root);
        if (!ed_prompt("FT root directory: ", input, sizeof(input))) {
                ed_msg("Cancelled");
                return;
        }
        if (input[0] == '\0') {
                snprintf(input, sizeof(input), "%s", def_root);
        }

        if (!ed_path_expand(input, expanded, sizeof(expanded))) {
                snprintf(expanded, sizeof(expanded), "%s", input);
        }
        if (!ed_path_abs(expanded, abs_root, sizeof(abs_root))) {
                snprintf(abs_root, sizeof(abs_root), "%s", expanded);
        }

        memset(&st, 0, sizeof(st));
        st.busy = 1;
        st.step = 1;
        snprintf(st.ft_root, sizeof(st.ft_root), "%s", abs_root);
        snprintf(st.work_dir, sizeof(st.work_dir), "/tmp/emc-ft-man-%ld",
                 (long)getpid());

        start_download_step();
}

void init(void) { ed_defun("ft-import-man-pages", import_man_pages_to_ft); }
