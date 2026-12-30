#ifndef ASCLIB_DEFS_TCB_H_
#define ASCLIB_DEFS_TCB_H_

#include "misc.h"

typedef struct _tcb tcb_t;
typedef struct cleanup_arrlist cleanup_arrlist_t;

typedef void* task_result_t;

typedef struct {
    void (*drop_)(void*);
    void* obj;
} object_drop_autocleanup_t;

typedef enum {
    UNITIALIZED = 0,
    RUNNING,
    READY,
    WAITING,
    FINISHED,
} task_status_t;

typedef enum {
    WAIT_NONE,
    WAIT_TASK,
    WAIT_FD,
    WAIT_CHANNEL,
    WAIT_TIMER
} wait_reason_t;

typedef struct _tcb {
    void* (*fptr)(void* arg);
    void* arg;            // Always 8-bytes
    usize arg_size;
    i32 arg_is_malloced;
    ctx_t ctx;

    // Clean up
    cleanup_arrlist_t* cleanup;
    void* tls;

    // Stack data
    u8* stack;
    usize stack_size;
    i32 guard_page;

    // Dispatcher data
    task_status_t status;
    wait_reason_t w_reason;
    union {
        usize task;
        i64 fd;
        u64 timestamp;
    } wait_for;

    // For non-initial tasks ('dynamic tasks')
    i32 dyn_created;
    usize await_group;
    i32 detached;
    void* returned;
    u8 ret_inline[16];
    i32 ret_is_inline;
} tcb_t;

#endif // ASCLIB_DEFS_TCB_H_
