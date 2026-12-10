#include "core.h"

int ed_prompt_c(const char* p, char* buf, int size,
                void (*gen)(const char*, void (*)(const char*))) {
        int n     = 0, c;
        buf[0]    = 0;
        hint[0]   = 0;
        prompting = 1;
        for (;;) {
                snprintf(msg, sizeof msg, "%s%s", p, buf);
                refresh();
                c = read_key();
                if (c == C('i')) {
                        if (gen) {
                                complete(buf, size, gen);
                                n = (int)strlen(buf);
                        }
                        continue;
                }
                hint[0] = 0;
                if (c == C('m') || c == C('j')) {
                        prompting = 0;
                        msg[0]    = 0;
                        return 1;
                } else if (c == C('g') || c == 27) {
                        prompting = 0;
                        setmsg("quit");
                        return 0;
                } else if (c == 127 || c == C('h')) {
                        if (n > 0) {
                                n      = u8_prev(buf, n);
                                buf[n] = 0;
                        }
                } else if (c == C('u')) {
                        n      = 0;
                        buf[0] = 0;
                } else if (c == C('w')) {
                        while (n > 0 && buf[n - 1] == ' ') n--;
                        while (n > 0 && buf[n - 1] != ' ' && buf[n - 1] != '/')
                                n--;
                        buf[n] = 0;
                } else if (IS_SELFINS(c)) {
                        char e[4];
                        int l =
                            c < 128 ? (e[0] = (char)c, 1) : u8_enc(c - U(0), e);
                        if (l && n + l < size) {
                                memcpy(buf + n, e, (size_t)l);
                                n += l;
                                buf[n] = 0;
                        }
                }
        }
}
