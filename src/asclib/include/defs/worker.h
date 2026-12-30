#ifndef ASCLIB_DEFS_WORKER_H_
#define ASCLIB_DEFS_WORKER_H_

#include "misc.h"
#include "TCB.h"

#define MAX_EVENTS 32

typedef enum {
    SLOT_EMPTY = 0,
    SLOT_TCB = 1,
    SLOT_VIRTUAL_RACE = 2,
    SLOT_VIRTUAL_JOINED = 3,
} task_slot_state_t;

typedef struct {
    union {
        tcb_t* tcb;
        usize  join_rem;
        u32    next_free;
    };
    u32               gen;
    task_slot_state_t state;
} task_slot_t;

#define TASK_CHUNK_SHIFT 8u
#define TASK_CHUNK_SIZE  (1u << TASK_CHUNK_SHIFT)
#define TASK_CHUNK_MASK  (TASK_CHUNK_SIZE - 1u)
#define TASK_FREE_NONE   UINT32_MAX

typedef struct {
    task_slot_t** chunks;
    usize         num_chunks;
    usize         chunks_cap;
    usize         capacity;
    u32           free_head;
    usize         running;
    usize         current;
    usize         initial;
} task_registry_t;

typedef struct {
    pthread_mutex_t lock;
    pthread_cond_t  cond;
    usize           initial_remaining;
    i32             initial_done;
    i32             all_done;
    i32             epoll_fd;
    struct epoll_event ready_events[MAX_EVENTS];
} worker_sync_t;

typedef struct _thread_worker {
    i32 custom_sigsegv_handler;

    pthread_t th;
    void* emergency_stack;
    void** returned_array;

    worker_sync_t sync;
    task_registry_t tasks;

    ctx_t sched_ctx;
} worker_t;

worker_t* worker_create(usize running, ...);
void worker_destroy(worker_t* task);

#endif // ASCLIB_DEFS_WORKER_H_
