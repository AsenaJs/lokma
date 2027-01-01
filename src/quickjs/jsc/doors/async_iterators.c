/// next(), return() and throw() of %AsyncFromSyncIteratorPrototype% on the cells of the generators (JSCoroutine.c): what `yield*` of an async generator calls on a synchronous iterator.
#include "JSCoroutine.h"

JSValue js_async_from_sync_iterator_next(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic)
{
    if (!js_is_object(this_val) || JSValue_asCell(this_val)->type != JSAsyncFromSyncIteratorType)
        return JS_ThrowTypeError(ctx, "not an Async-from-Sync Iterator");
    JSAsyncFromSyncIterator *iterator = (JSAsyncFromSyncIterator *)(void *)JSValue_asCell(this_val);
    JSValue argument = argc > 0 ? argv[0] : ValueEmpty;
    return magic == GEN_MAGIC_NEXT ? asyncFromSyncIteratorNext(ctx, iterator, argument) : magic == GEN_MAGIC_RETURN ? asyncFromSyncIteratorReturn(ctx, iterator, argument)
        : asyncFromSyncIteratorThrow(ctx, iterator, argument);
}
