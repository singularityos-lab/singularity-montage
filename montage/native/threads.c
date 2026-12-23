#define _GNU_SOURCE

#include "threads.h"

#include <pthread.h>
#include <signal.h>
#include <stdlib.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

typedef struct {
    pthread_mutex_t mutex;
    pthread_cond_t changed;
    int owners;
} gate_record;

uint64_t montage_gate_new (void) {
    gate_record *gate = calloc (1, sizeof (*gate));
    if (gate == NULL) return 0;
    pthread_mutex_init (&gate->mutex, NULL);
    pthread_condattr_t attributes;
    pthread_condattr_init (&attributes);
    pthread_condattr_setclock (&attributes, CLOCK_MONOTONIC);
    pthread_cond_init (&gate->changed, &attributes);
    pthread_condattr_destroy (&attributes);
    gate->owners = 1;
    return (uint64_t) (uintptr_t) gate;
}

static gate_record *gate_at (uint64_t gate) { return (gate_record *) (uintptr_t) gate; }

uint64_t montage_gate_retain (uint64_t gate) {
    if (gate != 0) __atomic_add_fetch (&gate_at (gate)->owners, 1, __ATOMIC_RELAXED);
    return gate;
}

void montage_gate_release (uint64_t gate) {
    if (gate == 0 || __atomic_sub_fetch (&gate_at (gate)->owners, 1, __ATOMIC_ACQ_REL) != 0) return;
    pthread_cond_destroy (&gate_at (gate)->changed);
    pthread_mutex_destroy (&gate_at (gate)->mutex);
    free (gate_at (gate));
}

void montage_gate_enter (uint64_t gate) { pthread_mutex_lock (&gate_at (gate)->mutex); }

void montage_gate_leave (uint64_t gate) { pthread_mutex_unlock (&gate_at (gate)->mutex); }

/* Waits inside the gate until another thread wakes it, or some time has passed when microseconds is not negative. */
void montage_gate_wait (uint64_t gate, int64_t microseconds) {
    gate_record *held = gate_at (gate);
    if (microseconds < 0) {
        pthread_cond_wait (&held->changed, &held->mutex);
        return;
    }
    struct timespec until;
    clock_gettime (CLOCK_MONOTONIC, &until);
    until.tv_sec += microseconds / 1000000;
    until.tv_nsec += microseconds % 1000000 * 1000;
    if (until.tv_nsec >= 1000000000) {
        until.tv_sec++;
        until.tv_nsec -= 1000000000;
    }
    pthread_cond_timedwait (&held->changed, &held->mutex, &until);
}

void montage_gate_wake (uint64_t gate) { pthread_cond_broadcast (&gate_at (gate)->changed); }

/* Adds to the number of open video readers of the program and gives the new number. */
int montage_open_readers (int change) {
    static int count;
    return __atomic_add_fetch (&count, change, __ATOMIC_RELAXED);
}

/* Lets the calling thread give way to the others. */
void montage_lower_priority (int nice) { setpriority (PRIO_PROCESS, (id_t) syscall (SYS_gettid), nice); }

/* Makes the calling thread sleep. */
void montage_rest (int64_t microseconds) { usleep ((useconds_t) microseconds); }

/* Makes writing to a program that went away an error instead of the end of this one. */
void montage_ignore_closed_pipes (void) { signal (SIGPIPE, SIG_IGN); }
