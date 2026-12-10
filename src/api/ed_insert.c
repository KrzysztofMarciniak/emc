#include "core.h"

#define MAXINSERT (256L * 1024 * 1024)

/* insert at the cursor; '\n' splits the line. bytes are inserted as they are
 * (valid UTF-8 or not). text over 256 MB is refused: it would not fit in the
 * undo history and could take the editor down. */
void ed_insert(const char* s) {
        const char* e;
        if (strnlen(s, MAXINSERT + 1) > (size_t)MAXINSERT) {
                setmsg("text too large to insert");
                return;
        }
        while (*s) {
                e = strchr(s, '\n');
                if (!e) e = s + strlen(s);
                insert_bytes(s, (int)(e - s));
                if (*e == '\n') {
                        insert_nl();
                        e++;
                }
                s = e;
        }
}
