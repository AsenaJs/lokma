/// Our own helper for the interface between the compiler and the runtime.
/// What the generator asks of the runtime's texts, away from its own headers, which compile without a C library.
#include "JSString.h"
#include "JSBigInt.h"

JSString *VM_sentinelString(VM *vm);
JSString *VM_sentinelString(VM *vm) { return VM_texts(vm)->smallStrings.sentinelString; }

void DFGElements_partsOfBigInt64(VM *vm, LocalAllocator **allocator, const Structure **structure, const JSBigInt **zero);
void DFGElements_partsOfBigInt64(VM *vm, LocalAllocator **allocator, const Structure **structure, const JSBigInt **zero)
{
    const VMBigInts *b = VM_bigInts(vm);
    *allocator = Heap_allocatorFor(vm, sizeof(JSBigInt) + sizeof(Digit), (CellAttributes){ DoesNotNeedDestruction, HeapCell_JSCell }, false);
    *structure = b->structure;
    *zero = b->zero;
}
