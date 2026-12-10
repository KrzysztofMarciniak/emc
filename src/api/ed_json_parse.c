#include "../json.h"

/* parse n bytes (n < 0: up to the NUL). NULL on error, err gets "message at
 * offset N". no editor state is touched: safe to call from a worker thread. */
EdJson* ed_json_parse(const char* s, int n, char* err, int errsz) {
        return json_parse_buf(s, n < 0 ? (s ? strlen(s) : 0) : (size_t)n, err,
                              errsz);
}
