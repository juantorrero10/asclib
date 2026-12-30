#ifndef ASCLIB_TASK_CONTROL_H_
#define ASCLIB_TASK_CONTROL_H_

#include <collections.h>

void __task_yield_impl(void);
void __task_wait_on_fd(i32 fd);
void __hm_await_free(void);

__attribute__((noreturn))
void task_trampoline(void);

typedef struct _await_any_result {
    void* winner_return;
    u8 winner_inline[16];
    i32 winner_is_inline;
    task_handle_t winner;
    usize winner_idx;
    task_handle_t* losers;
    usize num_losers;
    i32 some;
    void* (*select)(void);
    struct _await_any_result (*cut_losers)(void);
} any_result_t;

typedef struct _await_all_result {
    void** returns;
    usize amount;
    void (*none)(void);
    void* (*get)(usize);
} all_result_t;

#define TASK_SLOT(w, id) task_slot_at(&(w)->tasks, (id))
#define TASK_TCB(w, id)  (TASK_SLOT((w), (id))->tcb)
#define CURR_TCB(w)      TASK_TCB((w), (w)->tasks.current)

#define STATUS_OF(id) TASK_TCB(tl_worker, (id))->status
#define IS_WAITING_FOR(w, id, id2) (TASK_TCB((w), (id))->w_reason == WAIT_TASK && TASK_TCB((w), (id))->wait_for.task == (id2))
#define W_REASON(id) TASK_TCB(tl_worker, (id))->w_reason

#define NOTHING_AT(id) (TASK_SLOT(tl_worker, (id)) == NULL || TASK_SLOT(tl_worker, (id))->state == SLOT_EMPTY)
#define TCB_AT(id)     (TASK_SLOT(tl_worker, (id)) != NULL && TASK_SLOT(tl_worker, (id))->state == SLOT_TCB)
#define IS_VIRTUAL(id) (TASK_SLOT(tl_worker, (id)) != NULL && TASK_SLOT(tl_worker, (id))->state > SLOT_TCB)

#define SET_VIRTUAL_RACE(id)    (TASK_SLOT(tl_worker, (id))->state = SLOT_VIRTUAL_RACE)
#define SET_VIRTUAL_JOINED(id)  (TASK_SLOT(tl_worker, (id))->state = SLOT_VIRTUAL_JOINED)
#define IS_RACE(id)             (TASK_SLOT(tl_worker, (id)) != NULL && TASK_SLOT(tl_worker, (id))->state == SLOT_VIRTUAL_RACE)
#define IS_JOINED(id)           (TASK_SLOT(tl_worker, (id)) != NULL && TASK_SLOT(tl_worker, (id))->state == SLOT_VIRTUAL_JOINED)

#define SEPARATE_ID_GEN(handle, dst_id, dst_gen) do { \
    *(dst_gen) = (u32)(((handle) >> 32) & 0xFFFFFFFFu); \
    *(dst_id)  = ((handle) & 0xFFFFFFFFu); \
} while (0)

#define ASSERT_CONTEXT(worker, fn) do { \
    if (!(worker)) asc_error(PANIC_CONTEXT_VIOLATION, (fn), (any_t)0); \
} while (0)

#define LOWER_32(n) ((n) & 0xFFFFFFFFu)

#define ASSERT_VALID_HANDLE(worker, id, _expected_gen) do { \
    u32 __egen = (_expected_gen); \
    if ((id) == (worker)->tasks.current) asc_error(PANIC_AWAIT_SELF, "await()", (any_t)(((u64)__egen << 32) | (id))); \
    else { \
        task_slot_t* __slot = TASK_SLOT((worker), (id)); \
        if (!__slot || __slot->state == SLOT_EMPTY) { \
            asc_error(PANIC_AWAIT_INVALID_ID, "await", (any_t)(((u64)__egen << 32) | (id))); \
        } else if (__slot->gen != __egen) { \
            asc_error(WARN_STALE_HANDLE, "await", (any_t)(((u64)__egen << 32) | (id))); \
        } \
    } \
} while (0)

#define GET_FULL_HANDLE() ({ \
    task_slot_t* __slot = TASK_SLOT(w, w->tasks.current); \
    ((u64)__slot->gen << 32) | (u32)w->tasks.current; \
})

#define IS_STALE(th1) ({ \
    task_slot_t* __slot = TASK_SLOT(tl_worker, LOWER_32(th1)); \
    (!__slot || ((u32)((th1) >> 32) != __slot->gen)); \
})

#define HANDLE_IGNORE ((usize)-1)

void* __task_alloc_ret_val_impl(usize s, void* v);
void __task_await_ret_impl(task_handle_t th, void* out_buf, usize out_size);

#endif // ASCLIB_TASK_CONTROL_H_
