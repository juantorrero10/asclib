#include <string.h>
#include <stdio.h>
#include <collections.h>
#include <defs/worker.h>
#include <task_mem.h>
#include <task_control.h>

#define __DEBUG
#include <log.h>

/* ==================== TYPED COLLECTIONS INSTANCES =========================== */

make_arraylist_impl(u64, u64_arrlist)
make_arraylist_impl(object_drop_autocleanup_t, cleanup_arrlist)
make_hashmap_impl(usize, usize, u64_hashmap)

/* ==================== TIMER HEAP ============================================ */

timer_heap_t* heap_alloc(usize initial_capacity) {
    usize cap = initial_capacity ? initial_capacity : 4;
    timer_heap_t* ret = malloc(sizeof(timer_heap_t));
    ret->data = malloc(cap * sizeof(timeout_t));
    ret->capacity = cap;
    ret->size = 0;
    return ret;
}

void heap_dealloc(timer_heap_t** h) {
    if (!h || !(*h)) return;
    free((*h)->data);
    free(*h);
    *h = NULL;
}

timeout_t heap_pop(timer_heap_t* hp) {
    timeout_t root = hp->data[0];
    timeout_t last = hp->data[--hp->size];

    usize i = 0;
    while (i * 2 + 1 < hp->size) {
        usize child = i * 2 + 1;
        if (child + 1 < hp->size && hp->data[child + 1].timeout < hp->data[child].timeout) {
            child++;
        }

        if (last.timeout <= hp->data[child].timeout) break;

        hp->data[i] = hp->data[child];
        i = child;
    }
    hp->data[i] = last;
    return root;
}

void heap_push(timer_heap_t* hp, usize task_id, u64 timeout) {
    if (hp->size >= hp->capacity) {
        hp->capacity = (hp->capacity == 0) ? 4 : hp->capacity * 2;
        hp->data = realloc(hp->data, sizeof(timeout_t) * hp->capacity);
    }

    usize i = hp->size++;
    while (i > 0) {
        usize p = (i - 1) / 2;
        if (hp->data[p].timeout <= timeout) break;

        hp->data[i] = hp->data[p];
        i = p;
    }
    hp->data[i].th = task_id;
    hp->data[i].timeout = timeout;
}

/* ==================== DIRECT-INDEXED FD MAP ================================= */

#define MAX(a, b) (((a) >= (b)) ? (a) : (b))

fd_map_t* fd_map_alloc(void) {
    worker_t* w = tl_worker;
    usize cap = 3 + (w ? w->tasks.capacity : 16);
    fd_map_t* ret = malloc(sizeof(fd_map_t));
    ret->data = malloc(sizeof(task_handle_t) * cap);
    ret->occ = calloc(cap, sizeof(u8));
    ret->size = 0;
    ret->capacity = cap;
    return ret;
}

void fdm_free(fd_map_t** fdm) {
    if (!fdm || !(*fdm)) return;
    free((*fdm)->data);
    free((*fdm)->occ);
    free(*fdm);
    *fdm = NULL;
}

i32 fdm_add_entry(fd_map_t* fdm, i32 fd, task_handle_t th) {
    if (!fdm || fd < 0) return 0;
    if ((usize)fd >= fdm->capacity) {
        usize new_cap = MAX((usize)fd + 1, fdm->capacity * 2);
        fdm->data = realloc(fdm->data, sizeof(task_handle_t) * new_cap);
        fdm->occ = realloc(fdm->occ, new_cap);
        memset(fdm->occ + fdm->capacity, 0, new_cap - fdm->capacity);
        fdm->capacity = new_cap;
    }

    if (fdm->occ[fd] == 1 && fdm->data[fd] == th) {
        return 0;
    }

    fdm->data[fd] = th;
    fdm->size++;
    fdm->occ[fd] = 1;
    return 1;
}

i32 fdm_remove_entry(fd_map_t* fdm, i32 fd) {
    if (!fdm || fd < 0 || (usize)fd >= fdm->capacity || !fdm->occ[fd]) return 0;
    fdm->occ[fd] = 0;
    fdm->size--;
    return 1;
}

i32 fdm_contains(const fd_map_t* fdm, i32 fd) {
    if (!fdm || fd < 0 || (usize)fd >= fdm->capacity) return 0;
    return fdm->occ[fd] == 1;
}

/* ==================== PAGED TASK REGISTRY =================================== */

static void task_registry_add_chunk(task_registry_t* reg) {
    if (reg->num_chunks >= reg->chunks_cap) {
        usize new_cap = reg->chunks_cap ? reg->chunks_cap * 2 : 4;
        reg->chunks = realloc(reg->chunks, sizeof(task_slot_t*) * new_cap);
        reg->chunks_cap = new_cap;
    }

    usize base_idx = reg->num_chunks * TASK_CHUNK_SIZE;
    task_slot_t* chunk = calloc(TASK_CHUNK_SIZE, sizeof(task_slot_t));
    reg->chunks[reg->num_chunks++] = chunk;
    reg->capacity += TASK_CHUNK_SIZE;

    // Link new slots into the free-list in reverse order so low IDs pop first
    for (usize i = TASK_CHUNK_SIZE; i > 0; i--) {
        u32 slot_idx = (u32)(base_idx + i - 1);
        chunk[i - 1].gen = 0;
        chunk[i - 1].state = SLOT_EMPTY;
        chunk[i - 1].next_free = reg->free_head;
        reg->free_head = slot_idx;
    }
}

void task_registry_init(task_registry_t* reg, usize initial_tasks) {
    reg->chunks = NULL;
    reg->num_chunks = 0;
    reg->chunks_cap = 0;
    reg->capacity = 0;
    reg->free_head = TASK_FREE_NONE;
    reg->initial = initial_tasks;
    reg->running = initial_tasks;
    reg->current = initial_tasks ? (initial_tasks - 1) : 0;

    usize needed_chunks = (initial_tasks + TASK_CHUNK_SIZE - 1) / TASK_CHUNK_SIZE;
    if (needed_chunks == 0) needed_chunks = 1;

    reg->chunks_cap = needed_chunks > 4 ? needed_chunks : 4;
    reg->chunks = malloc(sizeof(task_slot_t*) * reg->chunks_cap);

    for (usize c = 0; c < needed_chunks; c++) {
        reg->chunks[c] = calloc(TASK_CHUNK_SIZE, sizeof(task_slot_t));
        reg->num_chunks++;
        reg->capacity += TASK_CHUNK_SIZE;
    }

    for (usize i = 0; i < initial_tasks; i++) {
        task_slot_t* slot = &reg->chunks[i >> TASK_CHUNK_SHIFT][i & TASK_CHUNK_MASK];
        slot->state = SLOT_TCB;
        slot->gen = 1;
        slot->tcb = NULL;
    }

    for (usize i = reg->capacity; i > initial_tasks; i--) {
        u32 idx = (u32)(i - 1);
        task_slot_t* slot = &reg->chunks[idx >> TASK_CHUNK_SHIFT][idx & TASK_CHUNK_MASK];
        slot->state = SLOT_EMPTY;
        slot->gen = 0;
        slot->next_free = reg->free_head;
        reg->free_head = idx;
    }
}

void task_registry_free(task_registry_t* reg) {
    if (!reg || !reg->chunks) return;
    for (usize c = 0; c < reg->num_chunks; c++) {
        free(reg->chunks[c]);
    }
    free(reg->chunks);
    reg->chunks = NULL;
    reg->num_chunks = 0;
    reg->chunks_cap = 0;
    reg->capacity = 0;
    reg->free_head = TASK_FREE_NONE;
}

u32 task_registry_alloc_slot(task_registry_t* reg, i32 is_virtual, u32* out_gen) {
    if (reg->free_head == TASK_FREE_NONE) {
        task_registry_add_chunk(reg);
    }

    u32 id = reg->free_head;
    task_slot_t* slot = task_slot_at(reg, id);
    reg->free_head = slot->next_free;

    if (slot->gen == 0) {
        slot->gen = 1;
    } else if (!is_virtual) {
        slot->gen++;
    }

    slot->tcb = NULL;
    slot->state = SLOT_TCB;
    if (out_gen) *out_gen = slot->gen;
    return id;
}

void task_registry_free_slot(task_registry_t* reg, u32 id) {
    task_slot_t* slot = task_slot_at(reg, id);
    if (!slot) return;
    slot->state = SLOT_EMPTY;
    slot->next_free = reg->free_head;
    reg->free_head = id;
}
