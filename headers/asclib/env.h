#ifndef ASCLIB_ENV_H_
#define ASCLIB_ENV_H_

#include <stdint.h>
#include <stdlib.h>

#include "core.h"

u64 __env_new_tls_key_impl(usize sz, void(*destructor)(void*));
void __env_local_get_impl(u64 key, void* buffer);
void __env_local_set_impl(u64 key, void* val);

#define ENV_DECLARE(type, name) \
    static u64 __tls_idx_##name = -1; \
    __attribute__((constructor)) void __init_tls_##name() { \
        __tls_idx_##name = __env_new_tls_key_impl(sizeof(type), NULL); \
    } \
    static inline type ENVGET_##name() { \
        type __tmp; __env_local_get_impl(__tls_idx_##name, &__tmp);\
        return __tmp; \
    } \
    static inline void ENVSET_##name(type val) { \
        type __temp = val;\
        __env_local_set_impl(__tls_idx_##name, (void*)&__temp); \
    }

#define ENV_DECLARE_DYN(type_deref, name, destructor) \
    static u64 __tls_idx_##name = -1; \
    __attribute__((constructor)) void __init_tls_##name() { \
        __tls_idx_##name = __env_new_tls_key_impl(sizeof(type_deref*), destructor); \
    } \
    static inline type_deref* ENVGET_##name() { \
        type_deref* __tmp; __env_local_get_impl(__tls_idx_##name, &__tmp);\
        return __tmp; \
    } \
    static inline void ENVSET_##name(type_deref* val) { \
        type_deref* __temp = val;\
        __env_local_set_impl(__tls_idx_##name, (void*)&__temp); \
    }\
    static inline void ENVSET_##name##_DEREF(type_deref val) {\
        type_deref* __tmp; __env_local_get_impl(__tls_idx_##name, &__tmp);\
        *__tmp = val;\
    }

#define ENV_DECLARE_NOSET(type, name) \
    static u64 __tls_idx_##name = -1; \
    __attribute__((constructor)) void __init_tls_##name() { \
        __tls_idx_##name = __env_new_tls_key_impl(sizeof(type), NULL); \
    } \
    static inline type ENVGET_##name() { \
        type __tmp; __env_local_get_impl(__tls_idx_##name, &__tmp);\
        return __tmp; \
    } \
    

// Hardcoded keys
ENV_DECLARE_NOSET(task_handle_t, SELF); // KEY = 0

#endif // ASCLIB_ENV_H_