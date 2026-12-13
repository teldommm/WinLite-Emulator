#pragma once
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
void* wl_hash_new(void);
void wl_hash_update(void*,const void*,size_t);
void wl_hash_finish(void*,void*);
#ifdef __cplusplus
}
#endif
