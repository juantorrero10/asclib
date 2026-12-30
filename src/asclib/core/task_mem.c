#include <assert.h>
#include <string.h>
#include <sys/mman.h>
#include <stdio.h>

#define __DEBUG

#include <ascerr.h>
#include <task_mem.h>
#include <task_control.h>
#include <task_stack.h>
#include <defs.h>
#include <dispatcher.h>
#include <log.h>
#include <collections.h>
#include <runtime.h>

task_handle_t __task_create_ex_impl(task_entry_t te, usize ov_stack_size, u32 __create_guard_page) {
    if (__create_guard_page > 1) __create_guard_page = 1;
    if (ov_stack_size == 0) ov_stack_size = te.n_pages * PAGE_SIZE;

    worker_t* w = tl_worker;
    ASSERT_CONTEXT(w, "__task_create_ex_impl()");

    i32 virtual_task = (te.fptr == NULL) ? 1 : 0;

    u32 final_gen = 1;
    u32 new_id = task_registry_alloc_slot(&w->tasks, virtual_task, &final_gen);
    task_slot_t* slot = task_slot_at(&w->tasks, new_id);

    if (!virtual_task) {
        tcb_t* nt = malloc(sizeof(tcb_t));
        *nt = (tcb_t){
            .fptr = te.fptr,
            .arg = te.value,
            .arg_size = te.arg_size,
            .cleanup = NULL,
            .status = UNITIALIZED,
            .stack_size = ov_stack_size,
            .arg_is_malloced = te.arg_malloced,
            .w_reason = WAIT_NONE,
            .wait_for.fd = -1,
            .ctx = { 0 },
            .tls = NULL,
            .dyn_created = 1,
            .await_group = (usize)-1,
            .detached = 0,
            .guard_page = (i32)__create_guard_page,
        };
        slot->tcb = nt;
        create_stack_frame(nt->stack_size, nt, (u32)nt->guard_page);
    } else {
        slot->tcb = NULL;
    }

    w->tasks.running++;

    task_handle_t final_handle = ((u64)final_gen << 32) | new_id;
    return final_handle;
}

task_handle_t __task_create_impl(task_entry_t te) {
    return __task_create_ex_impl(te, 0, 1);
}

void __task_destroy(task_handle_t t) {
    worker_t* w = tl_worker;
    assert(w);

    u32 id = (u32)LOWER_32(t);
    task_slot_t* slot = task_slot_at(&w->tasks, id);
    if (!slot) return;

    if (slot->state == SLOT_TCB && slot->tcb) {
        tcb_t* ta = slot->tcb;
        ta->w_reason = WAIT_NONE;
        if (ta->cleanup) {
            __drop_designated_objects(id, w);
            cleanup_arrlist_dealloc(&ta->cleanup);
        }
        if (ta->tls) {
            _env_call_destructors(ta);
            free(ta->tls);
        }
        if (ta->arg_is_malloced) free(ta->arg);
        if (ta->stack) dealloc_stack(ta);
        ta->stack = NULL;
        free(ta);
        slot->tcb = NULL;
    }

    task_registry_free_slot(&w->tasks, id);
    w->tasks.running--;
}
