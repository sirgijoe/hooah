/* Group 13 runtime guard: a list operation handed an Option or a Result (a wrong-tag value) must stop with a clean
   fault[R813] and exit code 1, never crash and never answer as if the value were an empty list. Built by run.sh. */
#include "hua_rt.h"
#include <string.h>
int main(int argc, char** argv) {
    HuaVal o = hua_absent();
    HuaVal r = hua_hold(hua_int(1));
    const char* w = argc > 1 ? argv[1] : "";
    if (strcmp(w, "pop") == 0) hua_list_pop(&o);
    if (strcmp(w, "slice") == 0) hua_slice_get(r, 0, 1, true);
    if (strcmp(w, "len") == 0) (void)hua_list_len(o);
    if (strcmp(w, "add") == 0) hua_list_add(&o, hua_int(3));
    if (strcmp(w, "sum") == 0) hua_list_sum(r);
    if (strcmp(w, "first") == 0) hua_list_first(o);
    if (strcmp(w, "contains") == 0) (void)hua_any_contains(o, hua_int(1));
    if (strcmp(w, "anylen") == 0) (void)hua_any_len(r);
    if (strcmp(w, "count") == 0) (void)hua_list_count(o, hua_int(1));
    if (strcmp(w, "get") == 0) hua_list_get(r, 0);
    if (strcmp(w, "set") == 0) hua_list_set(&o, 0, hua_int(1));
    return 0;
}
