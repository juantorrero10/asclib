#include <stdarg.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#define __DEBUG

#include <defs.h>
#include <dispatcher.h>
#include <task_mem.h>
#include <log.h>
#include <ascerr.h>
#include <collections.h>
#include <task_stack.h>


worker_t* worker_create(usize n_tasks, ...) {
    va_list args;

    assert(n_tasks > 0);

    worker_t* ret = calloc(sizeof(worker_t), 1);
    task_registry_init(&ret->tasks, n_tasks);

    va_start(args, n_tasks);

    for (usize i = 0; i < n_tasks; i++)
    {
        task_entry_t te = va_arg(args, task_entry_t);
        assert(te.fptr != NULL);
        tcb_t* nt = malloc(sizeof(tcb_t));
        *nt = (tcb_t){
            .fptr = te.fptr,
            .arg = te.value,
            .arg_size = te.arg_size,
            .arg_is_malloced = te.arg_malloced,
            .cleanup = NULL,
            .status = UNITIALIZED,
            .dyn_created = 0,
            .tls = NULL,
            .ctx = { 0 },
            .w_reason = WAIT_NONE,
            .wait_for.fd = -1,
            .await_group = (usize)-1,
            .guard_page = 1,
            .stack_size = te.n_pages * PAGE_SIZE,
        };

        task_slot_at(&ret->tasks, i)->tcb = nt;
        create_stack_frame(nt->stack_size, nt, (u32)nt->guard_page);
    }
    va_end(args);

    // Syncing
    pthread_mutex_init(&ret->sync.lock, NULL);
    pthread_cond_init(&ret->sync.cond, NULL);
    ret->sync.initial_remaining = n_tasks;

    // Epoll
    ret->sync.epoll_fd = epoll_create1(0);
    ASSERT_SYSCALL(ret, ret->sync.epoll_fd == -1, "epoll_create1");
    ret->sync.initial_done = 0;
    ret->custom_sigsegv_handler = 1;
    ret->th = 0;

    return ret;
}

void worker_destroy(worker_t* w) {
    assert(w);
    if (!w->sync.all_done && w->sync.initial_done) {
        asc_error(ERR_TASK_OUTLIVED_DESTROYER, "worker_destroy()", (any_t)0); 
    } else if (w->sync.initial_remaining){
        asc_error(PANIC_UNAWAITED_DESTROY, "worker_destroy()", (any_t)0);
    }

    for (usize i = 0; i < w->tasks.capacity; i++)
    {
        task_slot_t* slot = task_slot_at(&w->tasks, i);
        if (!slot || slot->state != SLOT_TCB || !slot->tcb) continue;
        tcb_t* t = slot->tcb;
        if (i < w->tasks.initial) {
            if (w->returned_array[i] != NULL) {
                free(w->returned_array[i]);
            }
            dealloc_stack(t);
        }
        if (t->cleanup) {
            __drop_designated_objects(i, w);
            cleanup_arrlist_dealloc(&(t->cleanup));
        }
        if (t->tls) {
            _env_call_destructors(t);
            free(t->tls);
        }
        free(t);
    }
    free(w->returned_array);
    if (w->custom_sigsegv_handler) free(w->emergency_stack);
    close(w->sync.epoll_fd);
    pthread_join(w->th, NULL);
    task_registry_free(&w->tasks);
    free(w);
}

void worker_run(worker_t* w, int __disable_custom_sigsegv_handler) {

    if (!w) return;
    if (!w->tasks.running || w->tasks.chunks == NULL) return;
    if (__disable_custom_sigsegv_handler) w->custom_sigsegv_handler = 0;

    pthread_mutex_lock(&w->sync.lock);
    w->sync.initial_done = 0;
    pthread_mutex_unlock(&w->sync.lock);
    
    //Spawn a thread
    pthread_create(&w->th, NULL, dispatcher, (void*)w);
}

/**
 * @brief Disable the SIGSEGV handler.
 * @brief It can often obfustcate stack traces for unrelated segfaults.
 */
void worker_disable_sigsegv(worker_t* w) {
    w->custom_sigsegv_handler = 0;
}


task_result_t* worker_await_all(worker_t* w) 
{
    if (!w) return NULL;
    pthread_join(w->th, NULL);
    w->sync.all_done = 1;
    return w->returned_array;
}

task_result_t* worker_await(worker_t* w) {

    if (!w) return NULL;
    pthread_mutex_lock(&w->sync.lock);
    while(!w->sync.initial_done) pthread_cond_wait(&w->sync.cond, &w->sync.lock);
    pthread_mutex_unlock(&w->sync.lock);

    if (w->tasks.running == 0) {
        w->sync.all_done = 1;
    }
    
    // We can return the results of the original tasks.
    // The detached tasks's retuned values get lost anyway.
    return w->returned_array;
}


