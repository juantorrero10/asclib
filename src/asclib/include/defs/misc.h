#ifndef ASCLIB_DEFS_MISC_H_
#define ASCLIB_DEFS_MISC_H_

#include <stdlib.h>
#include <pthread.h>
#include <sys/epoll.h>
#include <defs/types.h>

#define ASSERT_SYSCALL(worker, cond, name) do {\
    if (cond) {\
        perror(name);\
        free(worker);\
        return NULL;\
    }\
} while (0)

#define STATUS_RUNNABLE(s) (s == READY || s == UNITIALIZED)
#define SLEEPING(candidate) (candidate->status == WAITING && candidate->w_reason == WAIT_TIMER && candidate->wait_for.timestamp > 0)

typedef struct {
    u8* rsp;
    u8* rbp;
    u8* rbx;
    u8* r12;
    u8* r13;
    u8* r14;
    u8* r15;
} ctx_t;

typedef struct _task_entry {
    void* (*fptr)(void*);
    usize arg_size;
    void* value;
    usize n_pages;
    i32 arg_malloced;
} task_entry_t;

#define task_entry_ex(task_function, stack_pages, ...)              \
({                                                                  \
    __ASCLIB__##task_function##__ARGDECL __packet =                 \
                    (__ASCLIB__##task_function##__ARGDECL){         \
        ._d = 0,                                                    \
        __VA_ARGS__                                                 \
    };                                                              \
                                                                    \
    (task_entry_t){                                                 \
        .fptr = task_function,                                      \
        .value = &__packet,                                         \
        .arg_size = sizeof(__ASCLIB__##task_function##__ARGDECL),   \
        .n_pages = stack_pages                                      \
    };                                                              \
})

#endif // ASCLIB_DEFS_MISC_H_
