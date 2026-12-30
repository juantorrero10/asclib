#ifndef ASCLIB_RUNTIME_H_
#define ASCLIB_RUNTIME_H_

#include <defs.h>

void try_wake_up(tcb_t* candidate);
u64 get_time_ms(void);

void __claim_fd(i32 fd, usize task, u32 events);
void __release_fd_impl(i32 fd);

#endif // ASCLIB_RUNTIME_H_
