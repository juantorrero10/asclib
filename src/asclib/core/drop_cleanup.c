#include <collections.h>
#include <ascerr.h>
#include <channels.h>
#include <dispatcher.h>
#include <task_control.h>
#include <task_mem.h>

#define __DEBUG
#include <log.h>

#define INITIAL_CAP ((usize)2)

void __drop_cleanup_register_impl(object_drop_autocleanup_t oda) {
    worker_t* w = tl_worker;
    ASSERT_CONTEXT(w, "__drop_cleanup_register_impl()");

    tcb_t* t = CURR_TCB(w);
    if (!t->cleanup) {
        t->cleanup = cleanup_arrlist_alloc(INITIAL_CAP);
    }

    cleanup_arrlist_append(t->cleanup, oda);
}

void __drop_designated_objects(task_handle_t th, worker_t* w) {
    usize id = LOWER_32(th);

    if ((tl_worker && !TCB_AT(id)) || (!tl_worker && id >= w->tasks.initial)) {
        return;
    }

    tcb_t* t = TASK_TCB(w, id);
    if (!t || !t->cleanup) return;

    object_drop_autocleanup_t oda = { 0 };
    while (t->cleanup->size > 0) {
        if (cleanup_arrlist_pop(t->cleanup, &oda)) {
            if (oda.drop_) oda.drop_(oda.obj);
        }
    }
}
