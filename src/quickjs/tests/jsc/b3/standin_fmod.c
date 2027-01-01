/// operationFModDouble of the operations of numbers (JITOperationsArithmetic.c), whose address B3ReduceMemory.c compares: for tests of B3 that do not link the operations. Weak: the real one wins.
#include <math.h>
#include "operations.h"

__attribute__((weak)) JIT_OPERATION_ATTRIBUTES double operationFModDouble(double x, double y) { return fmod(x, y); }
