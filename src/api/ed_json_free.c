#include "../json.h"

/* free a tree returned by ed_json_parse (not a child value) */
void ed_json_free(EdJson* j) {
        JChunk *c, *nx;
        if (!j || !j->root) return;
        for (c = j->arena; c; c = nx) {
                nx = c->next;
                free(c);
        }
}
