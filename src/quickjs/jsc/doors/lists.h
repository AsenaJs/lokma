#ifndef LOKMA_JSC_LISTS_H
#define LOKMA_JSC_LISTS_H

#include "../borders/doors.h"

typedef enum JSArrayReadMethod {
    ArrayReadAt,
    ArrayReadIncludes,
    ArrayReadIndexOf,
    ArrayReadLastIndexOf
} JSArrayReadMethod;

JSValue js_try_array_read(JSArrayReadMethod method, JSValue receiver, int argc, const JSValue *argv);

#endif
