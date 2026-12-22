#pragma once
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
void* malloc(size_t n);
void free(void* p);
int abs(int v);
long labs(long v);
#ifdef __cplusplus
}
#endif
