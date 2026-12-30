#define _POSIX_C_SOURCE 199309L

#include <unistd.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <signal.h>
#include <sys/epoll.h>

//#define __DEBUG
//#define __DEBUG_STATES
//#define __DEBUG_OCCMAP
//#define __DEBUG_TIMERS
//#define __DEBUG_CTX

#include <dispatcher.h>
#include <log.h>
#include <task_control.h>
#include <task_mem.h>
#include <ascerr.h>
#include <task_stack.h>
#include <runtime.h>
#include <collections.h>

// Managed by sleep.c
#define TIMERS_INITIAL_CAP 16
extern TLS timer_heap_t* timers;

// Managed by task_control.c
extern TLS u64_hashmap_t* hmawait;

// Thread-local worker variable
TLS worker_t* tl_worker = NULL;


#ifdef __DEBUG_CTX
static void print_ctx(ctx_t* c) {
    printf("CONTEXT:\n");
    char* names[] = {"rsp", "rbp", "rbx", "r12", "r13", "r14", "r14"};
    for (size_t i = 0; i < 7; i++)
    {
        printf("%s: %016lx", names[i], (uint64_t)((uint8_t**)c)[i]);
        if ((i == 1 || i == 0) && ((uint8_t**)c)[i] != 0) printf(" -> 0x%012lx", *((uint64_t*)((uint8_t**)c)[i]));
        printf("\n");
    }
    
}
#endif
#ifdef __DEBUG_STATES
static void log_decision_state(worker_t* w, char* buff) {
    size_t spaces = 0;
    char* names[] = {"UNITIALIZED", "RUNNING", "READY", "WAITING", "FINISHED"};
    char* wait_for[] = {"WAIT_NONE", "WAIT_TASK", "WAIT_FD",  "WAIT_CHANNEL", "WAIT_TIMER"};
    size_t sz = 0;
    uint64_t num_to_show = 0;
    for (usize i = 0; i < w->tasks.capacity; i++)
    {
        task_slot_t* slot = TASK_SLOT(w, i);
        if (!slot || slot->state == SLOT_EMPTY) continue;
        if (i == w->tasks.current) { 
            sz += sprintf(buff + sz, "\033[90m[*]\033[1m\033[97m "); 
        }
        else sz += sprintf(buff + sz, "\033[90m[*] ");

        if (IS_VIRTUAL(i)) {
            sz += sprintf(buff + sz, "%zu: VIRTUAL\n", i);
        } else {
            tcb_t* ti = slot->tcb;
            if (ti->status == WAITING && ti->w_reason == WAIT_TIMER) {
                num_to_show = ti->wait_for.timestamp - get_time_ms();
            } else {
                if (ti->w_reason == WAIT_TASK) num_to_show &= 0xFFFFFFFF;
                num_to_show = ti->wait_for.timestamp;
            }
            spaces = 20 - strlen(names[ti->status]);
            sz += sprintf(buff + sz, "%zu: %s%.*s<%s -> %lu>\033[0m\n", i, names[ti->status], (i32)spaces, "                   ", 
            (ti->status == WAITING)? wait_for[ti->w_reason] : " _ ",
            (ti->status == WAITING)? num_to_show : 0 );
        }
    }
}
#endif


static void lazy_wait(worker_t* w) {
    // Calculate the next timer to wake up
    i64 timeout_ms = -1; // Default: block indefinitely if no timers
    u64 now = get_time_ms();
    usize top;

    assert(timers);

    // Erase invalid entries
    while (timers->size > 0) {
        top = timers->data[0].th;
        usize idx = LOWER_32(top);
        if (!TCB_AT(idx) || STATUS_OF(idx) == FINISHED || W_REASON(idx) != WAIT_TIMER || IS_STALE(top)) {
            heap_pop(timers);
            continue;
        }
        break;
    }

    #ifdef __DEBUG_TIMERS
    for (usize i = 0; i < timers->size; i++)
    {
        if (TCB_AT(LOWER_32(timers->data[i].th)))
            OKAY("T[%zu]: %lx (%lu ms)", i, timers->data[i].th, timers->data[i].timeout - now);
        else
            WARN("T[%zu]: %lx", i, timers->data[i].th);
    }
    #endif

    if (timers->size > 0) {
        u64 next_timer = timers->data[0].timeout;

        if (next_timer <= now) {
            timeout_ms = 0;
        } else {
            timeout_ms = (i32)(next_timer - now);
        }
    }

    // 2. Sleep until I/O OR the next timer
    i32 n_ready = epoll_wait(w->sync.epoll_fd, w->sync.ready_events, MAX_EVENTS, (i32)timeout_ms);

    // 3. Handle I/O wakeups
    for (i32 i = 0; i < n_ready; i++) {
        usize wake = w->sync.ready_events[i].data.u64;
        usize wake_l32 = LOWER_32(wake);
        task_slot_t* slot = TASK_SLOT(w, wake_l32);
        if (slot && slot->state == SLOT_TCB && slot->tcb && !IS_STALE(wake)) {
            slot->tcb->w_reason = WAIT_NONE;
            slot->tcb->status = READY;
        }
    }
}


// Centralized dispatcher: Round robin
void* dispatcher(void* arg) {
    worker_t* w = (worker_t*)arg;
    assert(w);
    tl_worker = w;
    w->returned_array = calloc(w->tasks.running, sizeof(task_result_t));
    assert(w->returned_array);
    
    if (w->custom_sigsegv_handler) set_sigsegv_handler();

    hmawait = NULL;
    
    tcb_t* t = NULL;
    tcb_t* t2 = NULL; (void)t2;

    timers = heap_alloc(TIMERS_INITIAL_CAP);

    #ifdef __DEBUG_STATES
    char states[1024];
    struct {
        usize curr;
        usize prev;
        task_status_t st;
    } last_dec;
    #endif

    for (;;) {
        // Get next runnable task: Round robin
        i32 all_done = 1;
        i32 found = 0;
        
        #ifdef __DEBUG_STATES
        usize buffer = w->tasks.current;
        log_decision_state(w, states);
        #endif        
        usize idx = 0;

        // Next task election.
        for (usize i = 0; i < w->tasks.capacity; i++)
        {
            idx = (w->tasks.current + 1 + i) % w->tasks.capacity;
            
            task_slot_t* slot = TASK_SLOT(w, idx);
            if (!slot || slot->state != SLOT_TCB || !slot->tcb) continue;
            tcb_t* cand = slot->tcb;
            
            // Candidate may be sleeping
            if (SLEEPING(cand)) {
                try_wake_up(cand);
            }

            if (cand->status != FINISHED) all_done = 0;

            if (STATUS_RUNNABLE(cand->status) && found == 0) {
                t = cand;
                w->tasks.current = idx;
                found = 1;
            }
        }
        #ifdef __DEBUG_STATES
        t2 = TASK_TCB(w, w->tasks.current);
        task_status_t ts = last_dec.st;
        if (TCB_AT(w->tasks.current)) ts = STATUS_OF(w->tasks.current);
        if (last_dec.curr != w->tasks.current || last_dec.st != ts || last_dec.prev != buffer){
            printf("%s", states);
            OKAY("found=%d, all_done=%d, previous=%zu, current=%zu, remaining=%zu, running=%zu\n", found, all_done, buffer, w->tasks.current, w->sync.initial_remaining, w->tasks.running);
        }
        last_dec.curr = w->tasks.current;
        if (TCB_AT(w->tasks.current)) last_dec.st = STATUS_OF(w->tasks.current);
        last_dec.prev = buffer;
        #endif

        #ifdef __DEBUG_OCCMAP
        printf("[*] Occupation map: ");
        for (usize i = 0; i < w->tasks.capacity; i++)
        {
            task_slot_t* s = TASK_SLOT(w, i);
            printf("%d, ", s ? (i32)s->state : 0);
        }
        printf("\n");
        #endif

        if (all_done) {
            break;
        }
        
        if (!found) {
            lazy_wait(w);
            continue;
        }

        if (t->status == UNITIALIZED && !t->stack) {
            create_stack_frame(t->stack_size, t, (u32)t->guard_page);
        }
        t->status = RUNNING;
        #ifdef __DEBUG_CTX
        INFO("TASK%zu ctx", tl_worker->tasks.current);
        print_ctx(&t->ctx);
        INFO("SCHED ctx");
        print_ctx(&w->sched_ctx);
        #endif
        
        _asm_ctx_switch_64(
            &t->ctx,
            &w->sched_ctx
        );
    
        if (t->ctx.rsp < t->stack + 128) {
            asc_error(PANIC_STACK_OVERFLOW_RSP_BOUND, "dispatcher()", (any_t)(void*)t->ctx.rsp);
        }

        if (STATUS_OF(w->tasks.current) == FINISHED) {
            #ifdef __DEBUG_DESTROY
            INFO("TASK<%zu> destroy", w->tasks.current);
            #endif
            if (CURR_TCB(w)->detached) {
                __task_destroy(w->tasks.current);
            }
            continue;
        }
    }

    i32 leaked_tasks = 0;
    for (usize i = w->tasks.initial; i < w->tasks.capacity; i++) {
        if (TCB_AT(i) && !TASK_TCB(w, i)->detached && STATUS_OF(i) != FINISHED) {
            leaked_tasks++;
        }
    }

    if (leaked_tasks) {
        asc_error(ERR_TASK_OUTLIVED_FATHER, "dispatcher()", (any_t)(i64)leaked_tasks);
    }

    __io_free_fdmap();
    __hm_await_free();
    heap_dealloc(&timers);

    return NULL;
} 
