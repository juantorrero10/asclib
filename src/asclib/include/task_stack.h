#ifndef ASCLIB_TASK_STACK_H_
#define ASCLIB_TASK_STACK_H_

#include <defs.h>

#define PAGE_SIZE 4096

void create_stack_frame(usize stack_size, tcb_t* t, u32 alloc_guard);
void dealloc_stack(tcb_t* t);
void set_sigsegv_handler(void);

#endif // ASCLIB_TASK_STACK_H_
