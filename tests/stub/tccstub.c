#include <stddef.h>

#include "libtcc.h"

TCCState* tcc_new(void) { return NULL; }

void tcc_set_error_func(TCCState* s, void* o, void (*f)(void*, const char*)) {
        (void)s;
        (void)o;
        (void)f;
}

void tcc_set_lib_path(TCCState* s, const char* p) {
        (void)s;
        (void)p;
}

int tcc_set_output_type(TCCState* s, int t) {
        (void)s;
        (void)t;
        return 0;
}

int tcc_add_include_path(TCCState* s, const char* p) {
        (void)s;
        (void)p;
        return 0;
}

int tcc_add_symbol(TCCState* s, const char* n, const void* v) {
        (void)s;
        (void)n;
        (void)v;
        return 0;
}

int tcc_compile_string(TCCState* s, const char* c) {
        (void)s;
        (void)c;
        return -1;
}

int tcc_relocate(TCCState* s) {
        (void)s;
        return -1;
}

void* tcc_get_symbol(TCCState* s, const char* n) {
        (void)s;
        (void)n;
        return NULL;
}

void tcc_delete(TCCState* s) { (void)s; }
