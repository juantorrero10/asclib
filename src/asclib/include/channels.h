#ifndef ASCLIB_CHANNELS_H_
#define ASCLIB_CHANNELS_H_

#include <collections.h>

typedef struct _asclib_oneshot_channel {
    u32 magic;
    void* payload;
    usize payload_sz;
    i32 sent;

    u64_arrlist_t* action_waiters;

    // -1: closed -2: reference state
    task_handle_t tx_owner;
    task_handle_t rx_owner;

    // -1: closed, -2: no waiters
    i32 tx_alive;
    task_handle_t rx_waiter;
} oneshot_t;

typedef struct _asclib_mpsc_channel {
    u32 magic;

    void* buffer;
    usize packet_size;
    usize capacity;
    usize count;
    usize head, tail;

    // Single consumer -> 1 receiving waiter
    task_handle_t rx_waiter;
    task_handle_t rx_owner;
    // Multiple producers
    u64_arrlist_t* tx_waiters;
    usize tx_rc;
} mpsc_t;

#endif // ASCLIB_CHANNELS_H_
