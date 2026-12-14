// Interpose only in the host fixture. Count the bound-sized reflection tables.
#include <stdlib.h>
void *count_reflection_calloc(size_t n, size_t size);
#define calloc count_reflection_calloc
