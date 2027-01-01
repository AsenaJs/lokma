/// Our own declarations for the port.
/// The slow functions of elements and enumerators, for the bodies, which take no header of the system.
#ifndef LOKMA_SLOW_PATHS_OF_ELEMENTS_H
#define LOKMA_SLOW_PATHS_OF_ELEMENTS_H
#include "SlowPathsOfNames.h"

#define FOR_EACH_SLOW_PATH_OF_ELEMENTS(OP) \
    OP(llint_slow_path_get_by_val) OP(slow_path_get_by_val_with_this) OP(llint_slow_path_put_by_val) OP(llint_slow_path_put_by_val_direct) OP(slow_path_put_by_val_with_this) \
    OP(llint_slow_path_in_by_val) OP(llint_slow_path_del_by_val) OP(llint_slow_path_put_getter_by_val) OP(llint_slow_path_put_setter_by_val) OP(slow_path_define_data_property) \
    OP(slow_path_define_accessor_property) OP(slow_path_get_property_enumerator) OP(slow_path_enumerator_next) OP(slow_path_enumerator_get_by_val) OP(slow_path_enumerator_in_by_val) \
    OP(slow_path_enumerator_put_by_val) OP(slow_path_enumerator_has_own_property)
#define LOKMA_SLOW_PATH(name) SlowPathFunction name;
FOR_EACH_SLOW_PATH_OF_ELEMENTS(LOKMA_SLOW_PATH)
#undef LOKMA_SLOW_PATH
/// IndexingType.h: a kind without its history and without CopyOnWrite.
enum { IndexingTypeMask = IndexingShapeMask | IsArray, ArrayWithUndecided = IsArray | UndecidedShape, ArrayWithContiguous = IsArray | ContiguousShape };
/// StructureRareData.cachedPropertyNameEnumeratorAndFlag: the prototypes have to be asked each time, because no watchpoint hangs on them.
enum { cachedPropertyNameEnumeratorIsValidatedViaTraversingFlag = 1 };
/// ArrayProfile::s_smallTypedArrayMaxLength.
#define SmallTypedArrayMaxLength INT32_MAX
#endif
