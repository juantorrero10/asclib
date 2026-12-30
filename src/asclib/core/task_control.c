#include <assert.h>
#include <string.h>
#include <stdio.h>
#include <sys/epoll.h>
#include <errno.h>

#define __DEBUG

#include <dispatcher.h>
#include <task_control.h>
#include <task_mem.h>
#include <ascerr.h>
#include <log.h>
#include <runtime.h>
#include <collections.h>

// 'Methods' in C.
TLS any_result_t* last_any_result = NULL;
TLS all_result_t* last_all_result = NULL;

// Store await dependencies: waiter_slot_id -> waited_handle
#define HM_INITIAL_CAPACITY 8
TLS u64_hashmap_t* hmawait = NULL;

static void* __any_result_select_method(void);
static any_result_t __any_result_cutloser_method(void);
static void* __all_result_get_method(usize n);
static void __all_result_none_method(void);

static void remove_dependencies(task_handle_t target);
void task_detach(task_handle_t target);

__attribute__((noreturn))
void task_trampoline(void) {
    worker_t* w = tl_worker;
    ASSERT_CONTEXT(w, "task_trampoline");
    tcb_t* t = CURR_TCB(w);

    void* res = t->fptr((void*)t->arg);

    if (!t->dyn_created) {
        w->returned_array[w->tasks.current] = res;

        pthread_mutex_lock(&w->sync.lock);
        w->sync.initial_remaining--;
        w->tasks.running--;
        if (w->sync.initial_remaining == 0) {
            w->sync.initial_done = 1;
            pthread_cond_broadcast(&w->sync.cond);
        }
        pthread_mutex_unlock(&w->sync.lock);
    } else {
        t->returned = res;
    }
    t->status = FINISHED;

    if (t->await_group != (usize)-1 && !t->detached) {
        remove_dependencies(t->await_group);
    }

    if (t->detached && !t->ret_is_inline) {
        free(t->returned);
    }

    _asm_ctx_switch_64(
        &w->sched_ctx,
        &t->ctx
    );

    __builtin_unreachable();
}

void __task_yield_impl(void) {
    worker_t* w = tl_worker;
    ASSERT_CONTEXT(w, "yield");

    tcb_t* t = CURR_TCB(w);
    if (t->status == RUNNING) {
        t->status = READY;
    }

    _asm_ctx_switch_64(
        &w->sched_ctx,
        &t->ctx
    );
}

static void* __task_await_impl_internal(task_handle_t th, i32 expect, void* out_buf, usize out_size) {
    worker_t* w = tl_worker;
    void* result = NULL;

    if (th == (task_handle_t)-1) return NULL;

    task_handle_t og = th;

    if (!hmawait) {
        hmawait = u64_hashmap_alloc(HM_INITIAL_CAPACITY);
    }

    ASSERT_CONTEXT(w, "await()");

    u32 gen = (u32)((th >> 32) & 0xFFFFFFFFu);

    if (th == HANDLE_IGNORE) {
        __task_yield_impl();
        return out_buf ? NULL : calloc(1, 8);
    } else {
        th &= 0xFFFFFFFFu;
        ASSERT_VALID_HANDLE(w, th, gen);
    }

    if (!TCB_AT(th) || STATUS_OF(th) == FINISHED) {
        i32 is_inline = 0;
        if (TCB_AT(th)) {
            tcb_t* finished = TASK_TCB(w, th);
            result = finished->returned;
            is_inline = finished->ret_is_inline;
        }
        if (expect && !result) {
            asc_error(WARN_EXPECT_NULL, "__task_await_impl()", (any_t)th);
        }
        if (out_buf) {
            if (result) {
                memcpy(out_buf, result, out_size);
                if (!is_inline) free(result);
            }
            result = NULL;
        } else if (is_inline) {
            void* copy = malloc(16);
            memcpy(copy, result, 16);
            result = copy;
        }
        __task_destroy(th);
        __task_yield_impl();
        return result;
    }

    usize current_id = w->tasks.current;
    tcb_t* t = TASK_TCB(w, current_id);

    t->status = WAITING;
    t->w_reason = WAIT_TASK;
    t->wait_for.task = th;

    assert(u64_hashmap_add(hmawait, w->tasks.current, og));

    TASK_TCB(w, th)->await_group = th & 0xFFFFFFFFu;

    _asm_ctx_switch_64(&w->sched_ctx, &t->ctx);

    if (!TCB_AT(th) || TASK_TCB(w, th)->detached) {
        asc_error(WARN_AWAITING_DETACHED_TASK, "__task_await_impl()", (any_t)th);
        CURR_TCB(w)->status = READY;
        return out_buf ? NULL : calloc(1, 8);
    }

    t = CURR_TCB(w);
    t->w_reason = WAIT_NONE;
    t->status = READY;

    tcb_t* target_tcb = TASK_TCB(w, th);
    result = target_tcb->returned;
    i32 is_inline = target_tcb->ret_is_inline;

    if (out_buf) {
        if (result) {
            memcpy(out_buf, result, out_size);
            if (!is_inline) free(result);
        }
        result = NULL;
    } else if (is_inline) {
        void* copy = malloc(16);
        memcpy(copy, result, 16);
        result = copy;
    }

    __task_destroy(th);

    return result;
}

void* __task_await_impl(task_handle_t th, i32 expect) {
    return __task_await_impl_internal(th, expect, NULL, 0);
}

void __task_await_ret_impl(task_handle_t th, void* out_buf, usize out_size) {
    __task_await_impl_internal(th, 1, out_buf, out_size);
}

any_result_t __task_await_any_impl(task_handle_t* handles, usize num_task) {
    worker_t* w = tl_worker;
    ASSERT_CONTEXT(w, "__task_await_any_impl");
    void* result;

    if (num_task == 0) return (any_result_t){0};

    if (!hmawait) {
        hmawait = u64_hashmap_alloc(HM_INITIAL_CAPACITY);
    }

    u32* gens = malloc(sizeof(u32) * num_task);

    any_result_t ret = { 0 };
    ret.select = __any_result_select_method;
    ret.cut_losers = __any_result_cutloser_method;
    ret.losers = malloc(sizeof(task_handle_t) * (num_task - 1));

    task_entry_t tvir = {
        .fptr = NULL,
        .arg_malloced = 0,
        .n_pages = 0
    };

    task_handle_t virtual = LOWER_32(__task_create_ex_impl(tvir, 0, 0));
    SET_VIRTUAL_RACE(LOWER_32(virtual));

    isize already_finished = -1;

    for (usize i = 0; i < num_task; i++) {
        SEPARATE_ID_GEN(handles[i], &handles[i], &gens[i]);
        ASSERT_VALID_HANDLE(w, handles[i], gens[i]);
        if (STATUS_OF(handles[i]) == FINISHED) {
            already_finished = (isize)handles[i];
            ret.winner_idx = i;
            break;
        }
        TASK_TCB(w, handles[i])->await_group = virtual;
    }

    if (already_finished != -1) {
        tcb_t* fin_tcb = TASK_TCB(w, (usize)already_finished);
        result = fin_tcb->returned;
        i32 is_inline = fin_tcb->ret_is_inline;
        if (is_inline && result) {
            memcpy(ret.winner_inline, result, sizeof(ret.winner_inline));
            ret.winner_is_inline = 1;
            ret.winner_return = ret.winner_inline;
        } else {
            ret.winner_return = result;
        }
        ret.some = (result != NULL);
        usize idx = 0;
        for (usize i = 0; i < num_task; i++) {
            if (handles[i] == (usize)already_finished) continue;
            if (TCB_AT(handles[idx])) TASK_TCB(w, handles[idx])->detached = 1;
            ret.losers[idx] = LOWER_32(handles[i]);
            idx++;
        }
        free(gens);
        __task_destroy((task_handle_t)already_finished);
        __task_yield_impl();
        ret.winner = (task_handle_t)already_finished;
        ret.num_losers = num_task - 1;
        last_any_result = malloc(sizeof(any_result_t));
        memcpy(last_any_result, &ret, sizeof(any_result_t));
        return ret;
    }

    tcb_t* cur_tcb = CURR_TCB(w);
    cur_tcb->w_reason = WAIT_TASK;
    cur_tcb->status = WAITING;
    cur_tcb->wait_for.task = virtual;

    assert(u64_hashmap_add(hmawait, w->tasks.current, virtual));

    _asm_ctx_switch_64(&w->sched_ctx, &cur_tcb->ctx);

    usize winner = (usize)-1;
    usize winner_idx = 0;
    usize n_losers = 0;
    for (usize i = 0; i < num_task; i++) {
        ASSERT_VALID_HANDLE(w, handles[i], gens[i]);

        if (STATUS_OF(handles[i]) == FINISHED) {
            if (winner == (usize)-1) {
                winner = handles[i];
                winner_idx = i;
            }
        } else {
            TASK_TCB(w, handles[i])->detached = 1;
            ret.losers[n_losers++] = handles[i];
        }
        TASK_TCB(w, handles[i])->await_group = (usize)-1;
    }

    assert(winner != (usize)-1);

    ret.num_losers = n_losers;
    ret.winner = winner;
    ret.winner_idx = winner_idx;

    if (!TCB_AT(winner) || TASK_TCB(w, winner)->detached) {
        free(gens);
        asc_error(WARN_AWAITING_DETACHED_TASK, "__task_await_impl()", (any_t)winner);
        CURR_TCB(w)->status = READY;
        ret.winner_return = calloc(1, 8);
        return ret;
    }

    tcb_t* win_tcb = TASK_TCB(w, winner);
    result = win_tcb->returned;
    i32 is_inline = win_tcb->ret_is_inline;
    ret.some = (result != NULL);

    if (is_inline && result) {
        memcpy(ret.winner_inline, result, sizeof(ret.winner_inline));
        ret.winner_is_inline = 1;
        ret.winner_return = (void*)1;
    } else {
        ret.winner_return = result;
    }

    __task_destroy(winner);
    __task_destroy(virtual);

    cur_tcb = CURR_TCB(w);
    cur_tcb->w_reason = WAIT_NONE;
    cur_tcb->wait_for.task = 0;

    last_any_result = malloc(sizeof(any_result_t));
    memcpy(last_any_result, &ret, sizeof(any_result_t));
    free(gens);

    return ret;
}

all_result_t __task_await_all_impl(task_handle_t* handles, usize num_task) {
    worker_t* w = tl_worker;
    ASSERT_CONTEXT(w, "__task_await_all_impl");

    if (num_task == 0) return (all_result_t){0};

    u32* gens = malloc(sizeof(u32) * num_task);

    if (!hmawait) {
        hmawait = u64_hashmap_alloc(HM_INITIAL_CAPACITY);
    }

    task_handle_t virtual = LOWER_32(__task_create_ex_impl(
        (task_entry_t){ .fptr = NULL, .arg_malloced = 0, .n_pages = 0 },
        0,
        0
    ));

    SET_VIRTUAL_JOINED(virtual);

    tcb_t* cur_tcb = CURR_TCB(w);
    cur_tcb->status = WAITING;
    cur_tcb->w_reason = WAIT_TASK;
    cur_tcb->wait_for.task = virtual;

    assert(u64_hashmap_add(hmawait, w->tasks.current, virtual));

    usize wait_amount = 0;
    for (usize i = 0; i < num_task; i++) {
        SEPARATE_ID_GEN(handles[i], &handles[i], &gens[i]);
        ASSERT_VALID_HANDLE(w, handles[i], gens[i]);
        if (STATUS_OF(handles[i]) == FINISHED || handles[i] == HANDLE_IGNORE) {
            handles[i] = (task_handle_t)-1;
            continue;
        }
        if (TASK_TCB(w, handles[i])->detached) {
            asc_error(WARN_AWAITING_DETACHED_TASK, "__task_await_all_impl()", (any_t)handles[i]);
            handles[i] = (task_handle_t)-1;
            continue;
        }
        TASK_TCB(w, handles[i])->await_group = virtual;
        wait_amount++;
    }

    TASK_SLOT(w, virtual)->join_rem = wait_amount;
    _asm_ctx_switch_64(&w->sched_ctx, &cur_tcb->ctx);

    all_result_t res = { 0 };
    res.amount = wait_amount;
    res.returns = malloc(sizeof(void*) * num_task);

    for (usize i = 0; i < num_task; i++) {
        if (handles[i] == HANDLE_IGNORE) continue;

        if (TCB_AT(handles[i])) {
            res.returns[i] = TASK_TCB(w, handles[i])->returned;
            __task_destroy(handles[i]);
        }
    }

    cur_tcb = CURR_TCB(w);
    cur_tcb->w_reason = WAIT_NONE;
    cur_tcb->wait_for.task = 0;

    __task_destroy(virtual);

    res.none = __all_result_none_method;
    res.get = __all_result_get_method;

    free(gens);

    if (last_all_result) { free(last_all_result->returns); free(last_all_result); }
    last_all_result = malloc(sizeof(all_result_t));
    memcpy(last_all_result, &res, sizeof(all_result_t));

    return res;
}

void __task_wait_on_fd(i32 fd) {
    worker_t* w = tl_worker;
    ASSERT_CONTEXT(w, "__task_wait_on_fd");
    tcb_t* t = CURR_TCB(w);

    t->w_reason = WAIT_FD;
    t->status = WAITING;
    t->wait_for.fd = fd;

    __task_yield_impl();
}

void task_detach(task_handle_t target) {
    worker_t* w = tl_worker;
    ASSERT_CONTEXT(w, "detach()");
    if (target == (usize)-1) {
        target = w->tasks.current;
    } else {
        target = LOWER_32(target);
    }
    if (!TCB_AT(target)) return;
    tcb_t* t = TASK_TCB(w, target);
    t->detached = 1;

    if (!hmawait || t->await_group == (usize)-1) return;
    remove_dependencies(t->await_group);
}

void* __task_alloc_ret_val_impl(usize s, void* src) {
    worker_t* w = tl_worker;
    if (w && TCB_AT(w->tasks.current)) {
        tcb_t* t = CURR_TCB(w);
        if (t->dyn_created && s <= sizeof(t->ret_inline)) {
            memcpy(t->ret_inline, src, s);
            t->ret_is_inline = 1;
            return t->ret_inline;
        }
    }
    void* dst = malloc(s);
    assert(dst);
    if (!dst) return NULL;
    memcpy(dst, src, s);
    return dst;
}

void __task_drop_impl(task_handle_t th) {
    worker_t* w = tl_worker;
    ASSERT_CONTEXT(w, "__task_drop_impl()");

    if (th == (task_handle_t)-1) {
        th = w->tasks.current;
    }

    th = LOWER_32(th);

    if (th == (usize)-1) {
        th = w->tasks.current;
    }

    if (!TCB_AT(th) || STATUS_OF(th) == FINISHED) {
        return;
    }

    assert(!IS_VIRTUAL(th));

    tcb_t* t = TASK_TCB(w, th);
    t->status = FINISHED;

    switch (t->w_reason) {
    case WAIT_TASK:
        if (hmawait) u64_hashmap_remove(hmawait, th);
        __task_drop_impl(t->wait_for.task);
        break;
    case WAIT_TIMER:
        t->wait_for.timestamp = 0;
        break;
    case WAIT_FD:
        __release_fd_impl((i32)t->wait_for.fd);
        break;
    default:
        break;
    }

    remove_dependencies(th);

    if (th < w->tasks.initial) {
        pthread_mutex_lock(&w->sync.lock);
        w->sync.initial_remaining--;
        w->tasks.running--;
        if (w->sync.initial_remaining == 0) {
            w->sync.initial_done = 1;
            pthread_cond_broadcast(&w->sync.cond);
        }
        pthread_mutex_unlock(&w->sync.lock);
    }

    if (th != w->tasks.current) {
        __task_destroy(th);
        return;
    }

    __task_yield_impl();
}

static void* __any_result_select_method(void) {
    if (!last_any_result) return NULL;
    void* ret = NULL;

    for (usize i = 0; i < last_any_result->num_losers; i++) {
        __task_drop_impl(last_any_result->losers[i]);
    }

    free(last_any_result->losers);
    if (last_any_result->winner_return) {
        ret = *(void**)last_any_result->winner_return;
        free(last_any_result->winner_return);
    }
    free(last_any_result);
    last_any_result = NULL;
    return ret;
}

static any_result_t __any_result_cutloser_method(void) {
    if (!last_any_result) {
        asc_error(WARN_RETURNING_NULL, "await_any::cut_losers()",
            (any_t)(void*)"cut_losers() method");
        return (any_result_t){ 0 };
    }

    for (usize i = 0; i < last_any_result->num_losers; i++) {
        __task_drop_impl(last_any_result->losers[i]);
    }

    free(last_any_result->losers);
    any_result_t ret = { 0 };
    memcpy(&ret, last_any_result, sizeof(any_result_t));
    free(last_any_result);
    last_any_result = NULL;
    return ret;
}

static void* __all_result_get_method(usize n) {
    if (!last_all_result) return NULL;
    void* ret = NULL;

    if (last_all_result->returns[n]) {
        ret = *(void**)last_all_result->returns[n];
        free(last_all_result->returns[n]);
    } else {
        if (!ret) asc_error(WARN_RETURNING_NULL, ".get()", (any_t)(void*)(".get() method on await_all()"));
    }
    free(last_all_result->returns);
    free(last_all_result);
    last_all_result = NULL;
    return ret;
}

static void __all_result_none_method(void) {
    if (!last_all_result) return;
    free(last_all_result->returns);
    free(last_all_result);
    last_all_result = NULL;
}

void __hm_await_free(void) {
    u64_hashmap_dealloc(&hmawait);
}

static void remove_dependencies(task_handle_t target) {
    worker_t* w = tl_worker;
    usize k, v;
    target &= 0xFFFFFFFFu;
    if (!hmawait) return;

    for (usize i = 0; i < hmawait->capacity; i++) {
        if (hmawait->occ[i] != HM_OCCUPIED) continue;
        k = hmawait->map[i].k;
        v = LOWER_32(hmawait->map[i].v);
        if (v == target && TCB_AT(k) && STATUS_OF(k) != FINISHED) {
            if (IS_JOINED(v)) {
                task_slot_t* vslot = TASK_SLOT(w, v);
                if (vslot->join_rem > 0) {
                    vslot->join_rem--;
                }
                if (vslot->join_rem > 0) continue;
            }
            STATUS_OF(k) = READY;
            assert(u64_hashmap_remove(hmawait, k));
        }
    }
}
