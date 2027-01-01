/// The instructions with an ArrayProfile, in the order of `UnlinkedCodeBlock.arrayProfiles`: FOR_EACH_OPCODE_WITH_SIMPLE_ARRAY_PROFILE, behind them iterator_next. After bytecode/Opcode.h
/// (three-clause BSD).
#ifndef LOKMA_OPCODES_WITH_PROFILES_H
#define LOKMA_OPCODES_WITH_PROFILES_H
typedef struct ArrayProfileAlone { ArrayProfile arrayProfile; } ArrayProfileAlone;
#define FOR_EACH_OPCODE_WITH_ARRAY_PROFILE_IN(X) \
    X(get_length, OpGetLength_Metadata, arrayProfile) X(get_by_val, ArrayProfileAlone, arrayProfile) X(in_by_val, ArrayProfileAlone, arrayProfile) \
    X(put_by_val, ArrayProfileAlone, arrayProfile) X(put_by_val_direct, ArrayProfileAlone, arrayProfile) X(enumerator_next, OpEnumerator_Metadata, arrayProfile) \
    X(enumerator_get_by_val, OpEnumerator_Metadata, arrayProfile) X(enumerator_in_by_val, OpEnumerator_Metadata, arrayProfile) \
    X(enumerator_put_by_val, OpEnumerator_Metadata, arrayProfile) X(enumerator_has_own_property, OpEnumerator_Metadata, arrayProfile) \
    X(new_array_with_species, OpNewArrayWithSpecies_Metadata, arrayProfile) X(call, OpCall_Metadata, arrayProfile) X(call_ignore_result, OpCall_Metadata, arrayProfile) \
    X(tail_call, OpCall_Metadata, arrayProfile) X(iterator_open, OpIteratorOpen_Metadata, arrayProfile) X(iterator_next, OpIteratorNext_Metadata, iterableProfile)
#endif
