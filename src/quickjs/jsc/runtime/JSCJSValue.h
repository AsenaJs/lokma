#ifndef LOKMA_JSC_JS_VALUE_H
#define LOKMA_JSC_JS_VALUE_H

#include "quickjs.h"

#ifdef LOKMA_CORE
enum { JSValue_InternalCellTag = JS_TAG_FIRST - 1 };
int JSValue_cellTag(const JSCell *cell);
#endif

static inline int JSValue_tag(JSValue value)
{
#ifdef LOKMA_CORE
    if (JSValue_isCell(value))
        return JSValue_cellTag(JSValue_asCell(value));
#endif
    return JS_VALUE_GET_TAG(value);
}

#endif
