#ifndef ASCLIB_CORE_H_
#define ASCLIB_CORE_H_

#include <stdlib.h>
#include <stdint.h>
#include <sys/types.h>

#ifndef ASCLIB_PRIMITIVES_DEFINED_
#define ASCLIB_PRIMITIVES_DEFINED_
#ifndef _WIN32
typedef signed char        i8;
typedef short              i16;
typedef int                i32;
typedef long               i64;
typedef unsigned char      u8;
typedef unsigned short     u16;
typedef unsigned int       u32;
typedef unsigned long      u64;
#else
typedef signed char        i8;
typedef short              i16;
typedef int                i32;
typedef long long          i64;
typedef unsigned char      u8;
typedef unsigned short     u16;
typedef unsigned int       u32;
typedef unsigned long long u64;
#endif
typedef size_t  usize;
typedef ssize_t isize;
#endif // ASCLIB_PRIMITIVES_DEFINED_

typedef struct _thread_worker worker_t;
typedef void* task_result_t;
typedef struct _al_th { usize val; } task_handle_t;

struct _asclib_opaque { void* __reserved; };

typedef struct _task_entry {
    void* (*fptr)(void*);
    usize arg_size;
    void* value;
    usize n_pages;
    i32 arg_malloced;
} task_entry_t;

typedef struct _await_any_result {
    void* winner_return;
    u8 winner_inline[16];
    i32 winner_is_inline;
    task_handle_t winner;
    usize winner_idx;
    task_handle_t* losers;
    usize num_losers;
    i32 some;

    /** @attention Unsafe method!!!!.
     * This methods is only guaranteed to work if called inmidiately after await_any()
     * It drops the loser task and get the winners result 
     * Dropping implies that alloced heap memory gets leaked if its not freed before dropping.
     */ 
    void* (*select)(void);
    // Same as select but we keep the any_result_t
    struct _await_any_result (*cut_losers)(void);
} any_result_t;

typedef struct _await_all_result {
    void** returns;
    usize amount;
    void (*none)(void);
    void* (*get)(usize);
} all_result_t;

typedef struct _cleanup_routine {
    void* __ctx;
    void (*cleanup)(void*);
} cleanup_routine_t;

#define TASK_DEFAULT_PAGES 5

/** 
 * @brief Macro for task creation.
 * 
 * Arg passed is an 8-byte array of content
 * Can be a pointer or a value of any format.
 * 
 * Union eliminates UB ensuring correct aligment 
 * and zeroing-out unused bytes for smaller formats like int, short, char
*/
#define task_entry(task_function, ...)                              \
({                                                                  \
    __ASCLIB__##task_function##__ARGDECL* __packet =                \
        malloc(sizeof(__ASCLIB__##task_function##__ARGDECL));       \
    *__packet = (__ASCLIB__##task_function##__ARGDECL){             \
        ._d = 0,                                                    \
        __VA_ARGS__                                                 \
    };                                                              \
                                                                    \
                                                                    \
    (task_entry_t){                                                 \
        .fptr = task_function,                                      \
        .value = __packet,                                          \
        .arg_size = sizeof(__ASCLIB__##task_function##__ARGDECL),   \
        .n_pages = TASK_DEFAULT_PAGES,                              \
        .arg_malloced = 1                                           \
    };                                                              \
})

#define task_entry_ex(task_function, stack_pages, ...)              \
({                                                                  \
    __ASCLIB__##task_function##__ARGDECL* __packet =                \
        malloc(sizeof(__ASCLIB__##task_function##__ARGDECL));       \
    *__packet = (__ASCLIB__##task_function##__ARGDECL){             \
        ._d = 0,                                                    \
        __VA_ARGS__                                                 \
    };                                                              \
                                                                    \
    (task_entry_t){                                                 \
        .fptr = task_function,                                      \
        .value = __packet,                                          \
        .arg_size = sizeof(__ASCLIB__##task_function##__ARGDECL),   \
        .n_pages = stack_pages,                                     \
        .arg_malloced = 1                                           \
    };                                                              \
})

// Recover the return value of one of the initial tasks
#define task_recover_from_worker(result_arr, index, type) *((type*)result_arr[index])

// TASK CREATION AND CONTROL

void __task_yield_impl(void);
void task_detach(task_handle_t t);
void* __task_alloc_ret_val_impl(usize s, void* src);
void* __task_await_impl(task_handle_t th, i32 expect);
void __task_await_ret_impl(task_handle_t th, void* out_buf, usize out_size);
any_result_t __task_await_any_impl(task_handle_t* handles, usize count);
all_result_t __task_await_all_impl(task_handle_t* handles, usize num_task);
task_handle_t __task_create_impl(task_entry_t te);
void __task_drop_impl(task_handle_t th);


// =========================== MACROS/ERGONOMICS =============================00

// === HELPERS ====
#define __ASCLIB_COUNT_ARGS(...) (sizeof((task_handle_t []){__VA_ARGS__}) / sizeof(task_handle_t ))

// For Header files (.h). Prototype function declaration
#define decl_async(return_type, name, ...)                                \
    typedef struct { size_t _d; __VA_ARGS__; } __ASCLIB__##name##__ARGDECL; \
    void* name(void* __arg)

// For source files (.c). Body function declaration
#define async(name, ...)                                \
    typedef struct { size_t _d; __VA_ARGS__; } __ASCLIB__##name##__ARGDECL; \
    void* name(void* __arg) {                           \
        __ASCLIB__##name##__ARGDECL* __args = (__ASCLIB__##name##__ARGDECL*)__arg;        \
        (void)__args;

// Async declaration compatible for "redefinitions"
#define async_(name, ...)                                \
    void* name(void* __arg) {                           \
        __ASCLIB__##name##__ARGDECL* __args = (__ASCLIB__##name##__ARGDECL*)__arg;        \
        (void)__args;

// This macro is just a documentation tool for functions that spawn tasks.
// Since they have to return task_handle_t it opaques the task real return type
#define async_task(type) task_handle_t

    
#define arg(name) (__args->name)


// Shut up the compiler
#define ignore_arg() (void)__arg



/**
 * @brief Return a value from a task.
 */
#define end_return(type, var) \
    do { \
        type __temp = var; \
        return __task_alloc_ret_val_impl(sizeof(type), &__temp); \
    } while(0); }

// Return nothing
#define end_return_void() return NULL; }

/**
 * @brief Return a value from a task.
 */
#define task_return(type, var) \
    do { \
        type __temp = var; \
        return __task_alloc_ret_val_impl(sizeof(type), &__temp); \
    } while(0);

// Return nothing
#define task_return_void() return NULL;



// await() but expect and recover a return value.
// Runtime will panic if we expect value on a function that returns void
#define await_ret(type, handle) ({ \
    type __val = (type){0}; \
    __task_await_ret_impl((handle), &__val, sizeof(type)); \
    __val; \
})

/**
 * @brief Awaiting something means blocking progress on the current until another finishes.
 * @note await() macro doesn't expect a return value, await_ret() does, use it instead.
 */
#define await(handle) do { \
    void* __ptr = __task_await_impl(handle, 0); \
    free(__ptr); \
} while(0)

/**
 * @brief   Block current task until of the task finishes.
 *          The one to finish first is considered the 'Winner'
 *          and the rest the 'Losers'
 * @returns Return value of the 'winner'
 * @attention 'Loser' task gets detached.
 * @attention This macro only works up to 8 tasks, 
 *             if you want more you need to manually call `__task_await_impl();`
 */
#define await_any(...) ({ \
    task_handle_t _group[] = { __VA_ARGS__ }; \
    __task_await_any_impl(_group, __ASCLIB_COUNT_ARGS(__VA_ARGS__)); \
})

#define await_all(...) ({ \
    task_handle_t _group[] = { __VA_ARGS__ }; \
    __task_await_all_impl(_group, __ASCLIB_COUNT_ARGS(__VA_ARGS__)); \
})

#define any_some_or(type, res, fallback)        \
    ({                                            \
        any_result_t _r = (res);                  \
        type _val = (type){0};                    \
        if (!_r.some) {                           \
            fallback;                             \
        } else {                                  \
            _val = _r.winner_is_inline ? *(type*)_r.winner_inline : *(type*)_r.winner_return; \
            if (!_r.winner_is_inline) free(_r.winner_return); \
        }                                         \
        _val;                                     \
    })

#define any_expect_winner_or(returned_type, expected_idx, await_any_block, fallback)        \
    ({                                                              \
        any_result_t _r = (await_any_block);                        \
        returned_type _val = (returned_type){0};                    \
        if ((_r.winner_idx) != (expected_idx)) {                    \
            fallback;                                               \
        } else {                                                    \
            _val = _r.winner_is_inline ? *(returned_type*)_r.winner_inline : *(returned_type*)_r.winner_return; \
            if (!_r.winner_is_inline) free(_r.winner_return);       \
        }                                                           \
        _val;                                                       \
    })


#define any_ret(type, result) ({\
    type __val = (result).winner_is_inline ? *(type*)(result).winner_inline : *(type*)(result).winner_return;\
    if (!(result).winner_is_inline) free((result).winner_return);\
    __val; \
})

/**
 * @brief Spawn a task using its name and argument values.
 * Uses designated initializers to ensure type safety.
 * Usage: task_spawn(my_func, .x = 10, .y = "hello");
 */
#define task_spawn(name, ...) ({ \
    __ASCLIB__##name##__ARGDECL _a = (__ASCLIB__##name##__ARGDECL){ __VA_ARGS__ }; \
    task_entry_t _te = { .fptr = name, .value = &_a, .arg_size = sizeof(__ASCLIB__##name##__ARGDECL), .n_pages = TASK_DEFAULT_PAGES , .arg_malloced = 0}; \
    __task_create_impl(_te); \
})

/**
 * @brief Spawn a task using its name and argument values.
 * Uses designated initializers to ensure type safety.
 * Usage: task_spawn(my_func, .x = 10, .y = "hello");
 */
#define task_spawn_ex(name, stack_pages, ...) ({ \
    __ASCLIB__##name##__ARGDECL _a = (__ASCLIB__##name##__ARGDECL){ __VA_ARGS__ }; \
    task_entry_t _te = { .fptr = name, .value = &_a, .arg_size = sizeof(__ASCLIB__##name##__ARGDECL), .n_pages = stack_pages , .arg_malloced = 0}; \
    __task_create_impl(_te); \
})

/**
 * @brief Yielding is voluntarialy giving control of the current thread back to the dispatcher.
 * The fundamental idea behind async execution. May not be used directly but almost every other actions yields at some point
 */
#define yield do { __task_yield_impl(); } while(0)

/**
 * @brief When a task 'detaches' its signals 
 * back to all its waiters to not wait for them.
 * Detaching also makes a task cleaup itself and guarantes to the runtime that it would not leak.
 * Return value of detached tasks get lost. 
 */
#define detach do { task_detach((task_handle_t){ -1 }); } while(0);


// WORKER FUNCTIONS
worker_t* worker_create(size_t running, ...);

/**
 * @brief Disable the SIGSEGV handler.
 * @brief It can often obfustcate stack traces for unrelated segfaults.
 */
void worker_disable_sigsegv(worker_t* w);

void worker_destroy(worker_t* worker);
void worker_run(worker_t* w);
task_result_t* worker_await_all(worker_t* w);
task_result_t* worker_await(worker_t* w);


#endif // WORKER_H_