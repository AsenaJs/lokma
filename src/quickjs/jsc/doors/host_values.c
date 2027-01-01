/// The bodies of host_values.h, in the unit of the engine. Over JSBigInt.c, JSOrderedHashTable.c, JSBoundFunction.c and ProxyObject.c.
#include "host_values.h"
#include "JSBigInt.h"
#include "JSBoundFunction.h"
#include "ProxyObject.h"
#include "maps.h"
#include "JSObjectElements.h"
#include "DateInstance.h"
#include "InternalFunction.h"

void js_big_words(JSValue v, JSBigWords *out)
{
    const JSBigInt *number = (const JSBigInt *)(const void *)JSValue_asCell(v);
    *out = (JSBigWords){ JSBigInt_sign(number), number->length, number->data };
}
JSValue js_big_from_words(JSGlobalObject *ctx, bool is_negative, const uint64_t *words, size_t length)
{
    while (length && !words[length - 1])
        length--;
    JSBigInt *number = length ? JSBigInt_tryCreateFrom(ctx, is_negative, words, length) : JSBigInt_createZero(ctx->rt);
    return number ? js_dup(JSValue_fromCell(&number->cell)) : JS_EXCEPTION;
}
size_t js_big_size(JSValue v) { return sizeof(JSBigInt) + ((const JSBigInt *)(const void *)JSValue_asCell(v))->length * sizeof(uint64_t); }

JSValue js_wrapped_value(const JSObject *wrapper)
{
    if (wrapper->cell.type == JSDateType)
        return JS_NewNumber(NULL, DateInstance_internalNumber((const DateInstance *)(const void *)wrapper));
    return ((const JSInternalFieldObject *)(const void *)wrapper)->internalFields[JSWrapperObject_WrappedValue];
}

/// The elements that lie beside each other from 0 on, holes among them; behind them come those of the sparse map, if there is one.
typedef struct VectorOfHost { const JSValue *slots; uint32_t length; uint8_t shape; const SparseArrayValueMap *rest; } VectorOfHost;
static VectorOfHost vectorOf(const JSObject *p)
{
    const uint8_t shape = JSObject_indexingShape(p);
    if (shape == NoIndexingShape || shape == UndecidedShape)
        return (VectorOfHost){ .shape = ContiguousShape };
    const IndexingHeader *header = Butterfly_indexingHeader(p->butterfly);
    if (shape != ArrayStorageShape && shape != SlowPutArrayStorageShape)
        return (VectorOfHost){ (const JSValue *)(const void *)p->butterfly, header->publicLength, shape, NULL };
    const ArrayStorage *storage = Butterfly_arrayStorage(p->butterfly);
    return (VectorOfHost){ storage->vector, header->publicLength < header->vectorLength ? header->publicLength : header->vectorLength, ContiguousShape, storage->sparseMap };
}
static bool isPresent(const VectorOfHost *v, uint32_t index) { return Butterfly_valueOfSlot(v->shape, v->slots[index]) != ValueEmpty; }
static uint32_t denseLength(const VectorOfHost *v)
{
    uint32_t i = 0;
    while (i < v->length && isPresent(v, i))
        i++;
    return i;
}
uint32_t js_dense_length(const JSObject *p)
{
    if (isTypedView(p->cell.type))
        return js_view_length(p);
    const VectorOfHost v = vectorOf(p);
    return denseLength(&v);
}
JSValue js_dense_element(const JSObject *p, uint32_t index)
{
    const VectorOfHost v = vectorOf(p);
    const JSValue held = Butterfly_valueOfSlot(v.shape, v.slots[index]);
    return JSValue_isDouble(held) ? JS_NewNumber(NULL, JSValue_asDouble(held)) : held;
}
bool js_is_dense(const JSObject *p)
{
    if (isTypedView(p->cell.type))
        return true;
    const VectorOfHost v = vectorOf(p);
    if (v.rest && v.rest->size)
        return false;
    uint32_t i = denseLength(&v);
    while (i < v.length && !isPresent(&v, i))
        i++;
    return i == v.length;
}
uint32_t js_next_index(VM *vm, JSObject *p, uint32_t from, uint32_t end)
{
    (void)vm;
    if (from >= end)
        return end;
    if (isTypedView(p->cell.type))
        return from < js_view_length(p) ? from : end;
    const VectorOfHost v = vectorOf(p);
    for (uint32_t i = from; i < v.length && i < end; i++)
        if (isPresent(&v, i))
            return i;
    uint32_t cursor = 0;
    for (const SparseArrayEntry *e; v.rest && (e = SparseArrayValueMap_next(v.rest, &cursor));)
        if (e->index >= from && e->index < end)
            end = e->index;
    return end;
}
typedef struct IndicesOfHost { uint32_t *indices, count; bool onlyEnumerable; } IndicesOfHost;
static void noteIndex(void *opaque, uint32_t index, uint32_t attributes)
{
    IndicesOfHost *all = opaque;
    if (all->onlyEnumerable && attributes & DontEnum)
        return;
    if (all->indices)
        all->indices[all->count] = index;
    all->count++;
}
uint32_t js_sparse_indices(VM *vm, JSObject *p, bool only_enumerable, uint32_t *indices)
{
    (void)vm;
    IndicesOfHost all = { indices, 0, only_enumerable };
    if (!js_is_dense(p))
        JSObject_forEachOwnIndex(p, noteIndex, &all);
    return all.count;
}
bool js_own_index(JSGlobalObject *ctx, JSObject *p, uint32_t index, JSOwnIndex *out)
{
    *out = (JSOwnIndex){ ValueEmpty, NULL, NULL };
    PropertySlot slot;
    PropertySlot_init(&slot);
    slot.internalMethodType = InternalMethodType_VMInquiry;
    if (index == UINT32_MAX || !JSObject_getOwnPropertySlotByIndex(ctx, p, index, &slot))
        return false;
    if (slot.attributes & Accessor) {
        const GetterSetter *accessor = (const GetterSetter *)(const void *)JSValue_asCell(slot.value);
        out->getter = GetterSetter_isGetterNull(accessor) ? NULL : accessor->getter;
        out->setter = GetterSetter_isSetterNull(accessor) ? NULL : accessor->setter;
    } else
        out->value = js_dup(PropertySlot_getValue(ctx, &slot, JS_ATOM_NULL, JSValue_fromCell(p)));
    return true;
}

bool js_collection_find(JSGlobalObject *ctx, JSObject *collection, JSValue key, JSValue *value)
{
    JSMapKey place;
    if (!js_map_key(ctx, collection, key, &place)) {
        VM_clearException(ctx->rt);
        return false;
    }
    return js_map_find(ctx, collection, &place, value);
}
void js_collection_walk_begin(JSGlobalObject *ctx, JSCollectionWalk *walk, JSObject *collection)
{
    *walk = (JSCollectionWalk){ .ctx = ctx, .storage = js_map_table(collection)->storage, .is_map = collection->cell.type == JSMapType, .key = ValueUndefined, .value = ValueUndefined };
}
bool js_collection_walk_next(JSCollectionWalk *walk)
{
    if (!walk->storage)
        return false;
    OrderedHashTableStep step = JSOrderedHashTable_transitAndNext(walk->ctx->rt, walk->storage, walk->is_map, walk->entry);
    walk->storage = step.storage;
    if (!step.storage)
        return false;
    walk->entry = step.entry + 1;
    walk->key = step.key;
    walk->value = step.value;
    return true;
}
void js_collection_walk_end(JSCollectionWalk *walk) { walk->storage = NULL; }
void js_collection_remove(JSGlobalObject *ctx, JSObject *collection, JSValue key)
{
    JSMapKey place;
    if (!js_map_key(ctx, collection, key, &place) || js_map_remove(ctx, collection, &place) < 0)
        VM_clearException(ctx->rt);
}
JSValue js_collection_copy(JSGlobalObject *ctx, JSObject *collection)
{
    JSOrderedHashTable *copy = JSOrderedHashTable_clone(ctx, js_map_table(collection), JSCell_structure(&collection->cell));
    return copy ? js_dup(JSValue_fromCell(&copy->object.cell)) : JS_EXCEPTION;
}
size_t js_collection_bytes(const JSObject *collection)
{
    if (js_map_is_weak(collection)) {
        const WeakMapImpl *map = (const WeakMapImpl *)(const void *)collection;
        return sizeof *map - sizeof(JSObject) + map->capacity * (collection->cell.type == JSWeakMapType ? 2 : 1) * sizeof(JSValue);
    }
    const JSCellButterfly *storage = ((const JSOrderedHashTable *)(const void *)collection)->storage;
    return sizeof(JSOrderedHashTable) - sizeof(JSObject) + (storage ? sizeof *storage + storage->header.vectorLength * sizeof(JSValue) : 0);
}

static JSInternalFieldObject *fieldsOfIterator(JSObject *iterator) { return (JSInternalFieldObject *)(void *)iterator; }
static bool collectionIteratorIsDone(JSObject *iterator) { return fieldsOfIterator(iterator)->internalFields[JSMapIterator_Storage] == JSValue_fromCell(VM_orderedHashTableSentinel(HeapCell_vm(iterator))); }
JSValue js_collection_of_iterator(JSObject *iterator, JSIteratorKindEnum *kind)
{
    const int32_t as = JSValue_asInt32(fieldsOfIterator(iterator)->internalFields[JSMapIterator_Kind]);
    *kind = as == IterationKind_Keys ? JS_ITERATOR_KIND_KEY : as == IterationKind_Values ? JS_ITERATOR_KIND_VALUE : JS_ITERATOR_KIND_KEY_AND_VALUE;
    return collectionIteratorIsDone(iterator) ? ValueUndefined : fieldsOfIterator(iterator)->internalFields[JSMapIterator_IteratedObject];
}
bool js_collection_iterator_next(JSGlobalObject *ctx, JSObject *iterator, JSValue *key, JSValue *value) { return JSMapIterator_nextKeyValue(ctx->rt, iterator, key, value); }
bool js_collection_walk_ahead(JSGlobalObject *ctx, JSCollectionWalk *walk, JSObject *iterator)
{
    if (collectionIteratorIsDone(iterator))
        return false;
    const JSInternalFieldObject *fields = fieldsOfIterator(iterator);
    js_collection_walk_begin(ctx, walk, (JSObject *)(void *)JSValue_asCell(fields->internalFields[JSMapIterator_IteratedObject]));
    if (fields->internalFields[JSMapIterator_Storage] != ValueEmpty)
        walk->storage = (JSCellButterfly *)(void *)JSValue_asCell(fields->internalFields[JSMapIterator_Storage]);
    walk->entry = (uint32_t)JSValue_asInt32(fields->internalFields[JSMapIterator_Entry]);
    return true;
}

int js_script_function_kind(JSValue v)
{
    const JSCode *code = js_function_code(v);
    return code ? js_code_kind(code) : -1;
}
JSValue js_bound_target(const JSObject *function) { return JSValue_fromCell(((const JSBoundFunction *)(const void *)function)->targetFunction); }
size_t js_bound_size(const JSObject *function)
{
    const JSBoundFunction *f = (const JSBoundFunction *)(const void *)function;
    return sizeof *f - sizeof(JSObject) + (f->boundArgsLength > JSBoundFunction_maxEmbeddedArgs ? sizeof(JSCellButterfly) + f->boundArgsLength * sizeof(JSValue) : 0);
}
JSValue js_bound_new(JSGlobalObject *ctx, JSValue target, JSValue receiver, int argc, const JSValue *argv, double length, JSValue name)
{
    JSBoundFunction *made = JSBoundFunction_create(ctx->rt, ctx, (JSObject *)(void *)JSValue_asCell(target), receiver, argv, (uint32_t)argc, length, (JSString *)(void *)JSValue_asCell(name));
    return made ? js_dup(JSValue_fromCell(made)) : JS_EXCEPTION;
}

JSObject *js_proxy_parts(const JSObject *proxy, JSObject **handler)
{
    const ProxyObject *p = (const ProxyObject *)(const void *)proxy;
    if (handler)
        *handler = ProxyObject_isRevoked(p) ? NULL : (JSObject *)(void *)JSValue_asCell(ProxyObject_handler(p));
    return ProxyObject_target(p);
}

size_t js_buffer_size(void) { return sizeof(ArrayBuffer) + sizeof(JSArrayBuffer) - sizeof(JSObject); }
size_t js_view_size(void) { return sizeof(JSArrayBufferView) - sizeof(JSObject); }
uint32_t js_class_count(const VM *vm) { return vm->classes.size; }
bool js_stack_is_low(VM *vm) { return vm->fields.softStackLimit && js_check_stack_overflow(vm, vm->maxStackSize / 4); }
