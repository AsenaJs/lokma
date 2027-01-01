#include "options.h"

#define LOKMA_DEFAULT_OF(type, name, value) .name = value,
__attribute__((weak)) OptionsStorage Options = { FOR_EACH_JSC_OPTION(LOKMA_DEFAULT_OF) };
#undef LOKMA_DEFAULT_OF
