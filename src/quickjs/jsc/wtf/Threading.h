/// A thread that another one may stop for a moment to read its registers. After wtf/Threading.h, wtf/posix/ThreadingPOSIX.cpp, wtf/ThreadMessage.h, wtf/PlatformRegisters.h (two-clause and three-clause BSD) as Bun's fork has
/// them: on Linux the signal is SIGPWR, a request names its thread, and a signal that nobody asked for does nothing. On macOS the kernel stops the thread, without a signal.
#ifndef LOKMA_THREADING_H
#define LOKMA_THREADING_H
#include <stdbool.h>
#include <stdint.h>

typedef struct PlatformRegisters { void *instructionPointer, *stackPointer, *framePointer; } PlatformRegisters;
/// [end, origin): the stack grows from origin down to end.
typedef struct StackBounds { uintptr_t origin, end; } StackBounds;
static inline bool StackBounds_contains(StackBounds b, const void *p) { return (uintptr_t)p >= b.end && (uintptr_t)p < b.origin; }

typedef struct Thread Thread;
/// The object of this thread, made at the first question. Whoever keeps it takes a reference; it outlives its thread.
Thread *Thread_currentSingleton(void);
void Thread_ref(Thread *t), Thread_deref(Thread *t);
StackBounds Thread_stack(const Thread *t);

/// Runs on the thread that asks while the other one stands. It takes no lock that the other may hold, and no memory unless the registers prove that the other one is in compiled code.
typedef void ThreadMessage(void *opaque, const PlatformRegisters *registers);
/// sendMessage. False: the thread is gone, stands on a stack that is not its own, or its registers cannot be had; nothing ran then.
bool Thread_sendMessage(Thread *t, ThreadMessage *message, void *opaque);
/// Once, before the first message: takes the signal. False if the host has it already; then nothing was changed.
bool Thread_initializeSuspension(void);
/// Where fork() must not find a message on its way: around the parts that the caller locks itself.
void Thread_prepareFork(void), Thread_parentAfterFork(void), Thread_childAfterFork(void);
#endif
