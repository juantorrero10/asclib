#ifndef ASCLIB_TASK_MEM_H_
#define ASCLIB_TASK_MEM_H_

#include <dispatcher.h>
#include <task_control.h>

void __task_destroy(task_handle_t t);
task_handle_t __task_create_impl(task_entry_t te);
task_handle_t __task_create_ex_impl(task_entry_t te, usize ov_stack_size, u32 __create_guard_page);
void __io_free_fdmap(void);
void __drop_designated_objects(task_handle_t th, worker_t* w);
void _env_call_destructors(tcb_t* t);

#endif // ASCLIB_TASK_MEM_H_
