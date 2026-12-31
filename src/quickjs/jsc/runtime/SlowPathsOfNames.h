/// The slow functions of names, for the bodies, which take no header of the system.
#ifndef LOKMA_SLOW_PATHS_OF_NAMES_H
#define LOKMA_SLOW_PATHS_OF_NAMES_H
#include "CommonSlowPaths.h"
#include "watch.h"

#define FOR_EACH_SLOW_PATH_OF_NAMES(OP) \
    OP(llint_slow_path_get_by_id) OP(llint_slow_path_get_by_id_direct) OP(llint_slow_path_get_by_id_with_this) OP(llint_slow_path_get_length) OP(slow_path_get_prototype_of) \
    OP(llint_slow_path_put_by_id) OP(slow_path_put_by_id_with_this) OP(llint_slow_path_del_by_id) OP(llint_slow_path_in_by_id) OP(llint_slow_path_put_getter_by_id) \
    OP(llint_slow_path_put_setter_by_id) OP(llint_slow_path_put_getter_setter_by_id) OP(llint_slow_path_get_private_name) OP(llint_slow_path_put_private_name) \
    OP(llint_slow_path_has_private_name) OP(llint_slow_path_set_private_brand) OP(llint_slow_path_check_private_brand) OP(llint_slow_path_has_private_brand) \
    OP(llint_slow_path_write_barrier_on_base)
#define LOKMA_SLOW_PATH(name) SlowPathFunction name;
FOR_EACH_SLOW_PATH_OF_NAMES(LOKMA_SLOW_PATH)
#undef LOKMA_SLOW_PATH

/// What the bodies of names and of elements share.
/// Is `value` a cell, and not the empty value?
LLINT_INLINE bool LLInt_isCell(EncodedJSValue value, uint64_t mask) { return !(value & mask) && value > ValueDeleted; }
/// loadPropertyAtVariableOffset, storePropertyAtVariableOffset.
LLINT_INLINE EncodedJSValue *LLInt_propertyAt(uint64_t object, PropertyOffset offset) { return (EncodedJSValue *)JSObject_locationForOffset((JSObject *)(uintptr_t)object, offset); }
LLINT_INLINE StructureID LLInt_structureID(uint64_t cell) { return ((const JSCell *)(uintptr_t)cell)->structureID; }
/// skipIfIsRememberedOrInEden, the other way round.
LLINT_INLINE bool LLInt_ownerNeedsBarrier(const CallFrame *cfr, uint64_t owner)
{
    return __atomic_load_n(&((const JSCell *)(uintptr_t)owner)->cellState, __ATOMIC_RELAXED) <= ((const HeapBarrierState *)(const void *)((const char *)cfr->codeBlock->vm + LLInt_barrierStateOffset))->barrierThreshold;
}
/// Behind the stores: the owner is operand 0 of the instruction.
#define LLINT_END_OF_STORE(name, base, storesCell) \
    do { \
        if ((storesCell) && __builtin_expect(LLInt_ownerNeedsBarrier(cfr, base), 0)) \
            LLINT_SLOW(name, llint_slow_path_write_barrier_on_base); \
        LLINT_DISPATCH(name); \
    } while (0)
#endif
