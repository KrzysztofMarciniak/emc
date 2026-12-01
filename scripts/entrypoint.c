/* entrypoint.c - loaded by emc at startup. edit to change what gets loaded. */

void init(void)
{
    ed_prefix(C('x'), 1000);
    ed_msg("C-x C-c quit | C-x C-f open | M-x command | M-: eval C | C-x b buffer");
    ed_load("movement.c");
    ed_load("edit.c");
    ed_load("kill.c");
    ed_load("search.c");
    ed_load("buffer.c");
    ed_load("file.c");
    ed_load("eval.c");
    ed_load("home.c");
}
