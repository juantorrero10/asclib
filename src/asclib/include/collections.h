#ifndef ASCLIB_COLLECTIONS_H_
#define ASCLIB_COLLECTIONS_H_

#include <stdlib.h>
#include <string.h>
#include <defs/types.h>
#include <defs/worker.h>

typedef usize task_handle_t;

/* ==================== TYPED ARRAYLIST TEMPLATE ============================== */

#define make_arraylist(T, name) \
    typedef struct name { \
        T* data; \
        usize size; \
        usize capacity; \
    } name##_t; \
    name##_t* name##_alloc(usize initial_capacity); \
    void name##_dealloc(name##_t** arr); \
    void name##_append(name##_t* arr, T entry); \
    i32 name##_pop(name##_t* arr, T* out); \
    i32 name##_pop_front(name##_t* arr, T* out);

#define make_arraylist_impl(T, name) \
    name##_t* name##_alloc(usize initial_capacity) { \
        usize cap = initial_capacity ? initial_capacity : 4; \
        name##_t* ret = malloc(sizeof(name##_t)); \
        ret->data = malloc(sizeof(T) * cap); \
        ret->capacity = cap; \
        ret->size = 0; \
        return ret; \
    } \
    void name##_dealloc(name##_t** arr) { \
        if (!arr || !(*arr)) return; \
        free((*arr)->data); \
        free(*arr); \
        *arr = NULL; \
    } \
    void name##_append(name##_t* arr, T entry) { \
        if (arr->size >= arr->capacity) { \
            usize new_cap = arr->capacity ? arr->capacity * 2 : 4; \
            arr->data = realloc(arr->data, sizeof(T) * new_cap); \
            arr->capacity = new_cap; \
        } \
        arr->data[arr->size++] = entry; \
    } \
    i32 name##_pop(name##_t* arr, T* out) { \
        if (!arr || arr->size == 0) return 0; \
        T val = arr->data[arr->size - 1]; \
        arr->size--; \
        if (out) *out = val; \
        return 1; \
    } \
    i32 name##_pop_front(name##_t* arr, T* out) { \
        if (!arr || arr->size == 0) return 0; \
        T val = arr->data[0]; \
        if (arr->size > 1) { \
            memmove(arr->data, arr->data + 1, sizeof(T) * (arr->size - 1)); \
        } \
        arr->size--; \
        if (out) *out = val; \
        return 1; \
    }

/* ==================== TYPED HASHMAP TEMPLATE ================================ */

#define HM_EMPTY     ((u8)0)
#define HM_OCCUPIED  ((u8)1)
#define HM_TOMBSTONE ((u8)2)

static inline u64 __hm_hash_u64(u64 x) {
    x ^= x >> 30;
    x *= 0xbf58476d1ce4e5b9ULL;
    x ^= x >> 27;
    x *= 0x94d049bb133111ebULL;
    x ^= x >> 31;
    return x;
}

#define make_hashmap(K, V, name) \
    typedef struct { \
        K k; \
        V v; \
    } name##_entry_t; \
    typedef struct name { \
        name##_entry_t* map; \
        u8* occ; \
        usize size; \
        usize tombstones; \
        usize capacity; \
    } name##_t; \
    name##_t* name##_alloc(usize initial_capacity); \
    void name##_dealloc(name##_t** hm); \
    i32 name##_add(name##_t* hm, K k, V v); \
    i32 name##_remove(name##_t* hm, K k); \
    i32 name##_get(const name##_t* hm, K k, V* out);

#define make_hashmap_impl(K, V, name) \
    static usize name##__next_pow2(usize n) { \
        usize p = 8; \
        while (p < n) p <<= 1; \
        return p; \
    } \
    static void name##__rehash(name##_t* hm, usize new_cap) { \
        name##_entry_t* old_map = hm->map; \
        u8* old_occ = hm->occ; \
        usize old_cap = hm->capacity; \
        hm->map = malloc(sizeof(name##_entry_t) * new_cap); \
        hm->occ = calloc(new_cap, sizeof(u8)); \
        hm->capacity = new_cap; \
        hm->size = 0; \
        hm->tombstones = 0; \
        usize mask = new_cap - 1; \
        for (usize i = 0; i < old_cap; i++) { \
            if (old_occ[i] == HM_OCCUPIED) { \
                usize idx = (usize)__hm_hash_u64((u64)old_map[i].k) & mask; \
                while (hm->occ[idx] == HM_OCCUPIED) { \
                    idx = (idx + 1) & mask; \
                } \
                hm->map[idx] = old_map[i]; \
                hm->occ[idx] = HM_OCCUPIED; \
                hm->size++; \
            } \
        } \
        free(old_map); \
        free(old_occ); \
    } \
    name##_t* name##_alloc(usize initial_capacity) { \
        usize cap = name##__next_pow2(initial_capacity); \
        name##_t* ret = malloc(sizeof(name##_t)); \
        ret->map = malloc(sizeof(name##_entry_t) * cap); \
        ret->occ = calloc(cap, sizeof(u8)); \
        ret->capacity = cap; \
        ret->size = 0; \
        ret->tombstones = 0; \
        return ret; \
    } \
    void name##_dealloc(name##_t** hm) { \
        if (!hm || !(*hm)) return; \
        free((*hm)->map); \
        free((*hm)->occ); \
        free(*hm); \
        *hm = NULL; \
    } \
    i32 name##_add(name##_t* hm, K k, V v) { \
        if ((hm->size + hm->tombstones + 1) * 10 >= hm->capacity * 7) { \
            usize new_cap = (hm->size * 2 >= hm->capacity) ? hm->capacity * 2 : hm->capacity; \
            name##__rehash(hm, new_cap); \
        } \
        usize mask = hm->capacity - 1; \
        usize idx = (usize)__hm_hash_u64((u64)k) & mask; \
        usize first_tomb = (usize)-1; \
        for (;;) { \
            u8 state = hm->occ[idx]; \
            if (state == HM_EMPTY) { \
                usize dst = (first_tomb != (usize)-1) ? first_tomb : idx; \
                if (first_tomb != (usize)-1) hm->tombstones--; \
                hm->map[dst].k = k; \
                hm->map[dst].v = v; \
                hm->occ[dst] = HM_OCCUPIED; \
                hm->size++; \
                return 1; \
            } \
            if (state == HM_OCCUPIED) { \
                if (hm->map[idx].k == k) return 0; \
            } else if (first_tomb == (usize)-1) { \
                first_tomb = idx; \
            } \
            idx = (idx + 1) & mask; \
        } \
    } \
    i32 name##_remove(name##_t* hm, K k) { \
        if (!hm || hm->size == 0) return 0; \
        usize mask = hm->capacity - 1; \
        usize idx = (usize)__hm_hash_u64((u64)k) & mask; \
        for (usize probed = 0; probed < hm->capacity; probed++) { \
            u8 state = hm->occ[idx]; \
            if (state == HM_EMPTY) return 0; \
            if (state == HM_OCCUPIED && hm->map[idx].k == k) { \
                hm->occ[idx] = HM_TOMBSTONE; \
                hm->size--; \
                hm->tombstones++; \
                return 1; \
            } \
            idx = (idx + 1) & mask; \
        } \
        return 0; \
    } \
    i32 name##_get(const name##_t* hm, K k, V* out) { \
        if (!hm || hm->size == 0) return 0; \
        usize mask = hm->capacity - 1; \
        usize idx = (usize)__hm_hash_u64((u64)k) & mask; \
        for (usize probed = 0; probed < hm->capacity; probed++) { \
            u8 state = hm->occ[idx]; \
            if (state == HM_EMPTY) return 0; \
            if (state == HM_OCCUPIED && hm->map[idx].k == k) { \
                if (out) *out = hm->map[idx].v; \
                return 1; \
            } \
            idx = (idx + 1) & mask; \
        } \
        return 0; \
    }

/* ==================== COLLECTION INSTANCES ================================== */

make_arraylist(u64, u64_arrlist)
make_arraylist(object_drop_autocleanup_t, cleanup_arrlist)
make_hashmap(usize, usize, u64_hashmap)

/* ==================== TIMER HEAP ============================================ */

typedef struct {
    task_handle_t th;
    u64 timeout;
} timeout_t;

typedef struct {
    timeout_t* data;
    usize size;
    usize capacity;
} timer_heap_t;

timer_heap_t* heap_alloc(usize initial_capacity);
void heap_dealloc(timer_heap_t** h);
void heap_push(timer_heap_t* hp, usize task_id, u64 timeout);
timeout_t heap_pop(timer_heap_t* hp);

/* ==================== DIRECT-INDEXED FD MAP ================================= */

typedef struct _fd_map {
    task_handle_t* data;
    usize size;
    usize capacity;
    u8* occ;
} fd_map_t;

fd_map_t* fd_map_alloc(void);
void fdm_free(fd_map_t** fdm);
i32 fdm_add_entry(fd_map_t* fdm, i32 fd, task_handle_t th);
i32 fdm_remove_entry(fd_map_t* fdm, i32 fd);
i32 fdm_contains(const fd_map_t* fdm, i32 fd);

/* ==================== PAGED TASK REGISTRY =================================== */

void task_registry_init(task_registry_t* reg, usize initial_tasks);
void task_registry_free(task_registry_t* reg);
u32 task_registry_alloc_slot(task_registry_t* reg, i32 is_virtual, u32* out_gen);
void task_registry_free_slot(task_registry_t* reg, u32 id);

static inline task_slot_t* task_slot_at(const task_registry_t* reg, usize id) {
    u32 idx = (u32)(id & 0xFFFFFFFFu);
    if (!reg || (usize)idx >= reg->capacity) return NULL;
    return &reg->chunks[idx >> TASK_CHUNK_SHIFT][idx & TASK_CHUNK_MASK];
}

#endif // ASCLIB_COLLECTIONS_H_
