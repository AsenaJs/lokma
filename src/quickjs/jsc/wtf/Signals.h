/// What a fault in compiled code means. After wtf/threads/Signals.h and .cpp (two-clause BSD), the way without Mach exceptions (`useMachForExceptions` is off), which JavaScriptCore has for every system.
#ifndef LOKMA_SIGNALS_H
#define LOKMA_SIGNALS_H
#include "Threading.h"

/// Runs on the thread that met the fault. True: it is dealt with, and the instruction runs again.
typedef bool AccessFaultHandler(const PlatformRegisters *registers);
/// Takes SIGSEGV and SIGBUS, once in a process. What was there before gets every fault that is not ours, on the alternate stack if it asked for one.
bool activateAccessFaultHandler(AccessFaultHandler *handler);
#endif
