#include <string.h>

#include <dispatcher.h>
#include <collections.h>
#include <task_control.h>
#include <ascerr.h>

// Global variable, maps key to memory index
u64_arrlist_t* _env_tls_idx_table = NULL;
u64_hashmap_t* _env_tls_destructor_table = NULL;
usize _env_total_stack_size = 0;

#define GET_SIZE(key) ({ \
    u64 sz = ((key) == 0) ? _env_tls_idx_table->data[(key)] : (_env_tls_idx_table->data[(key)] - _env_tls_idx_table->data[(key) - 1]); \
    (usize)sz; \
})

#define INITIAL_TLS_SIZE 4

static void __set_hardcoded_keys(void);

static void _env_tls_global_teardown(void) {
    if (_env_tls_idx_table) {
        u64_arrlist_dealloc(&_env_tls_idx_table);
    }
    if (_env_tls_destructor_table) {
        u64_hashmap_dealloc(&_env_tls_destructor_table);
    }
}

u64 __env_new_tls_key_impl(usize sz, void (*destructor)(void*)) {
    if (!_env_tls_idx_table) {
        _env_tls_idx_table = u64_arrlist_alloc(INITIAL_TLS_SIZE);
    }
    if (!_env_tls_destructor_table) {
        _env_tls_destructor_table = u64_hashmap_alloc(INITIAL_TLS_SIZE);
    }

    u64_arrlist_append(_env_tls_idx_table, (u64)(_env_total_stack_size + sz));
    u64 new_key = (u64)(_env_tls_idx_table->size - 1);
    if (destructor != NULL) {
        u64_hashmap_add(_env_tls_destructor_table, (usize)new_key, (uintptr_t)destructor);
    }
    atexit(_env_tls_global_teardown);

    _env_total_stack_size += sz;

    return new_key;
}

void __env_local_get_impl(u64 key, void* buffer) {
    worker_t* w = tl_worker;
    ASSERT_CONTEXT(w, "__env_local_get_impl()");
    tcb_t* t = CURR_TCB(w);

    u64 idx = (key > 0) ? _env_tls_idx_table->data[key - 1] : 0;
    usize size = (usize)(_env_tls_idx_table->data[key] - idx);

    if (!t->tls) {
        t->tls = calloc(1, _env_total_stack_size);
        __set_hardcoded_keys();
    }

    memcpy(buffer, (u8*)t->tls + idx, size);
}

void __env_local_set_impl(u64 key, void* val) {
    worker_t* w = tl_worker;
    ASSERT_CONTEXT(w, "__env_local_set_impl()");
    tcb_t* t = CURR_TCB(w);

    u64 idx = (key > 0) ? _env_tls_idx_table->data[key - 1] : 0;
    usize size = (usize)(_env_tls_idx_table->data[key] - idx);

    if (key < 1) {
        asc_error(WARN_KEY_READONLY, "__env_local_set_impl", (any_t)key);
        return;
    }

    if (!t->tls) {
        t->tls = calloc(1, _env_total_stack_size);
        __set_hardcoded_keys();
    }

    memcpy((u8*)t->tls + idx, val, size);
}

static void __set_hardcoded_keys(void) {
    worker_t* w = tl_worker;
    u64 t = GET_FULL_HANDLE();
    memcpy(CURR_TCB(w)->tls, &t, sizeof(u64));
}

static void __env_local_get_of(u64 key, void* buffer, tcb_t* t) {
    u64 idx = (key > 0) ? _env_tls_idx_table->data[key - 1] : 0;
    usize size = (usize)(_env_tls_idx_table->data[key] - idx);

    if (!t->tls) {
        return;
    }

    memcpy(buffer, (u8*)t->tls + idx, size);
}

void _env_call_destructors(tcb_t* t) {
    if (!_env_tls_destructor_table) return;
    void (*curr)(void*) = NULL;
    void* ptr = NULL;
    for (usize i = 0; i < _env_tls_destructor_table->capacity; i++) {
        if (_env_tls_destructor_table->occ[i] != HM_OCCUPIED) continue;
        u64 key = (u64)_env_tls_destructor_table->map[i].k;
        curr = (void (*)(void*))_env_tls_destructor_table->map[i].v;
        __env_local_get_of(key, &ptr, t);
        if (ptr != NULL) curr(ptr);
        ptr = NULL;
    }
}
