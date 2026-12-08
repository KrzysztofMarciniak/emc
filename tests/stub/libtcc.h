#ifndef LIBTCC_STUB_H
#define LIBTCC_STUB_H
typedef struct TCCState TCCState;
#define TCC_OUTPUT_MEMORY 1
TCCState *tcc_new(void);
void tcc_set_error_func(TCCState *, void *, void (*)(void *, const char *));
void tcc_set_lib_path(TCCState *, const char *);
int tcc_set_output_type(TCCState *, int);
int tcc_add_include_path(TCCState *, const char *);
int tcc_add_symbol(TCCState *, const char *, const void *);
int tcc_compile_string(TCCState *, const char *);
int tcc_relocate(TCCState *);
void *tcc_get_symbol(TCCState *, const char *);
void tcc_delete(TCCState *);
#endif
