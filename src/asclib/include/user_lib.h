#ifndef ASCLIB_CORE_H_
#define ASCLIB_CORE_H_

#include <stdlib.h>
#include <stdint.h>

#include <task_control.h>
#include <defs/misc.h>

#define TASK_DEFAULT_PAGES 2

// Recover the return value of one of the initial tasks
#define task_recover_from_worker(result_arr, index, type) *((type*)result_arr[index])

// TASK CREATION AND CONTEOL


void __task_yield_impl(void);
void task_detach(task_handle_t t);
void* __task_alloc_ret_val_impl(usize s, void* src);
void* __task_await_impl(task_handle_t th, i32 expect);
any_result_t __task_await_any_impl(task_handle_t* handles, usize count);
all_result_t __task_await_all_impl(task_handle_t* handles, usize num_task);
task_handle_t __task_create_ex_impl(task_entry_t te, usize ov_stack_size, u32 __create_guard_page);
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
    void* __ptr = __task_await_impl(handle, 1); \
    type __val = *(type*)__ptr; \
    free(__ptr); \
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


#define any_ret(type, result) ({\
    void* __ptr = result.winner_return;\
    type __val = *(type*)__ptr; free(__ptr); \
    __val; \
})

/**
 * @brief Spawn a task using its name and argument values.
 * Uses designated initializers to ensure type safety.
 * Usage: task_spawn(my_func, .x = 10, .y = "hello");
 */
#define task_spawn(name, ...) ({ \
    __ASCLIB__##name##__ARGDECL* _a = malloc(sizeof(__ASCLIB__##name##__ARGDECL)); \
    *_a = (__ASCLIB__##name##__ARGDECL){ __VA_ARGS__ }; \
    task_entry_t _te = { .fptr = name, .value = _a, .arg_size = sizeof(__ASCLIB__##name##__ARGDECL), .n_pages = TASK_DEFAULT_PAGES , .arg_malloced = 1}; \
    __task_create_impl(_te); \
})

#define task_spawn_ex(name,stack_bytes, guardpage, ...) ({ \
    __ASCLIB__##name##__ARGDECL* _a = malloc(sizeof(__ASCLIB__##name##__ARGDECL)); \
    *_a = (__ASCLIB__##name##__ARGDECL){ __VA_ARGS__ }; \
    task_entry_t _te = { .fptr = name, .value = _a, .arg_size = sizeof(__ASCLIB__##name##__ARGDECL), .n_pages = 0 , .arg_malloced = 1}; \
    __task_create_ex_impl(_te, stack_bytes, guardpage); \
})
/**
 * @brief Extended task_new macro
 * @param n_pages N of memory pages (normally 4Kb) allocated as a stack.
 */
#define task_new_ex(fptr, arg_type, value, n_pages) ({\
    task_handle_t __val = __task_create_impl(task_entry_ex(fptr, arg_type, value, n_pages)); \
    __val; \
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


#endif // WORKER_H_