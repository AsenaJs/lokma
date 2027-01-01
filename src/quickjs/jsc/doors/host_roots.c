/// The bodies of `host_roots.h`. In the unit of the engine.
#include "JSBoundFunction.h"
#include "JSInternalFieldObject.h"

/// JSModuleDef begins with its cell (jsc/doors/modules.c).
void js_module_edge(VM *vm, const void *owner, const JSModuleDef *to) { (void)to, Heap_writeBarrierOwner(vm, (JSCell *)(uintptr_t)owner); }
void js_module_edge_mark(VM *vm, const JSModuleDef *to, void (*mark)(VM *vm, struct JSGCObjectHeader *cell))
{
    if (to)
        mark(vm, (struct JSGCObjectHeader *)(uintptr_t)to);
}
JSValue js_module_edge_value(const JSModuleDef *to) { return to ? js_dup(JSValue_fromCell(to)) : ValueUndefined; }

bool js_proxy_is_callable(const JSObject *proxy) { return JSValue_isCallable(JSValue_fromCell(proxy)); }
JSValue js_bound_receiver(const JSObject *function) { return ((const JSBoundFunction *)(const void *)function)->boundThis; }
void js_array_iterator_go_to(JSGlobalObject *ctx, JSObject *iterator, uint32_t index)
{
    (void)ctx, ((JSInternalFieldObject *)(void *)iterator)->internalFields[JSArrayIterator_Index] = JS_NewNumber(ctx, index);
}
bool js_bigint_bits(const JSBigInt *number, bool *isNegative, uint64_t *bits)
{
    *isNegative = JSBigInt_sign(number);
    *bits = JSBigInt_toBigUInt64(number);
    return !number->length || (number->length == 1 && (!*isNegative || number->data[0] <= (uint64_t)1 << 63));
}
