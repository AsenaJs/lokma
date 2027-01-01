#include "quickjs.h"
#include <assert.h>

#ifdef LOKMA_CORE
static const JSCell *expected;
static int result;

int JSValue_cellTag(const JSCell *cell)
{
    assert(cell == expected);
    return result;
}
#endif

int main(void)
{
    _Alignas(16) JSCell cells[2] = {0};
    const int tags[] = { JS_TAG_SYMBOL, JS_TAG_STRING, JS_TAG_OBJECT, JS_TAG_BIG_INT, JS_TAG_MODULE, JS_TAG_FUNCTION_BYTECODE };
    for (size_t i = 0; i < sizeof tags / sizeof *tags; ++i) {
        int tag = tags[i];
#ifdef LOKMA_CORE
        JSCell *cell = &cells[i % 2];
        expected = cell;
        result = tag;
#else
        JSCell *cell = &cells[1];
        ((uint8_t *)cells)[sizeof(JSCell) + JS_CELL_KIND_AT] = (uint8_t)(-1 - tag);
#endif
        JSValue value = JS_MKPTR(tag, cell);
        assert(JS_VALUE_GET_TAG(value) == tag);
        assert(JS_VALUE_GET_NORM_TAG(value) == tag);
        assert(JS_IsString(value) == (tag == JS_TAG_STRING));
        assert(JS_IsSymbol(value) == (tag == JS_TAG_SYMBOL));
        assert(JS_IsBigInt(value) == (tag == JS_TAG_BIG_INT));
        assert(JS_IsObject(value) == (tag == JS_TAG_OBJECT));
        assert(JS_IsModule(value) == (tag == JS_TAG_MODULE));
    }
#ifndef LOKMA_CORE
    ((uint8_t *)cells)[sizeof(JSCell) + JS_CELL_KIND_AT] = JS_CELL_KIND_OF_COROUTINE;
    assert(JS_VALUE_GET_TAG(JSValue_fromCell(&cells[1])) == JS_TAG_FUNCTION_BYTECODE);
#endif
    assert(JS_VALUE_GET_TAG(JS_UNDEFINED) == JS_TAG_UNDEFINED);
    assert(JS_VALUE_GET_TAG(JSValue_fromInt32(7)) == JS_TAG_INT);
    return 0;
}
