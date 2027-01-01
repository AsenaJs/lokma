#ifndef LOKMA_DOORS_MAPS_H
#define LOKMA_DOORS_MAPS_H
#include "JSGlobalObject.h"
#include "JSOrderedHashTable.h"
#include "JSInternalFieldObject.h"
#include "WeakClasses.h"
#include "IteratorOperations.h"

_Static_assert(JSSetType == JSMapType + 1 && JSWeakSetType == JSWeakMapType + 1, "the types of a map and of its set lie side by side");
_Static_assert(JS_CLASS_SET == JS_CLASS_MAP + 1 && JS_CLASS_WEAKMAP == JS_CLASS_MAP + 2 && JS_CLASS_WEAKSET == JS_CLASS_MAP + 3, "MAGIC_SET and MAGIC_WEAK count the classes");

typedef struct JSMapKey { JSValue value; uint32_t hash; } JSMapKey;

static inline bool js_map_is_weak(const JSObject *p) { return p->cell.type == JSWeakMapType || p->cell.type == JSWeakSetType; }
static inline JSOrderedHashTable *js_map_table(JSObject *p) { return (JSOrderedHashTable *)(void *)p; }
static inline JSObject *js_map_this(JSContext *ctx, JSValueConst v, int class_id)
{
    static const uint8_t types[] = { JSMapType, JSSetType, JSWeakMapType, JSWeakSetType };
    if (JSValue_isCell(v) && v != ValueEmpty && JSValue_asCell(v)->type == types[class_id - JS_CLASS_MAP])
        return (JSObject *)(void *)JSValue_asCell(v);
    if (!JS_IsObject(v))
        JS_GetOpaque2(ctx, v, class_id);
    else
        JS_ThrowTypeErrorInvalidClass(ctx, class_id);
    return NULL;
}
static JSValue js_map_new(JSContext *ctx, JSValueConst new_target, int class_id) { return js_create_from_ctor(ctx, new_target, class_id); }
static inline uint32_t js_map_size(JSObject *p) { return JSOrderedHashTable_size(js_map_table(p)); }

static inline bool js_map_key(JSContext *ctx, JSObject *p, JSValueConst value, JSMapKey *key)
{
    if (js_map_is_weak(p)) {
        *key = (JSMapKey){ canBeHeldWeakly(value) ? value : ValueEmpty, 0 };
        return true;
    }
    key->value = normalizeMapKey(ctx, value);
    if (key->value == ValueEmpty)
        return false;
    key->hash = jsMapHash(ctx, key->value);
    return key->hash != UINT32_MAX || !js_has_exception(JS_GetRuntime(ctx));
}
static inline JSValue js_weak_map_get(JSObject *p, const JSMapKey *key)
{
    return key->value == ValueEmpty ? ValueUndefined : JSWeakMap_get((JSWeakMap *)(void *)p, JSValue_asCell(key->value));
}
static inline bool js_map_find(JSContext *ctx, JSObject *p, const JSMapKey *key, JSValueConst *value)
{
    if (js_map_is_weak(p)) {
        if (key->value == ValueEmpty || !WeakMapImpl_has((WeakMapImpl *)(void *)p, JSValue_asCell(key->value)))
            return false;
        if (value)
            *value = p->cell.type == JSWeakMapType ? js_weak_map_get(p, key) : ValueUndefined;
        return true;
    }
    JSCellButterfly *storage = js_map_table(p)->storage;
    bool isMap = p->cell.type == JSMapType;
    uint32_t index = storage ? JSOrderedHashTable_findNormalized(JS_GetRuntime(ctx), storage, isMap, key->value, key->hash) : (uint32_t)JSOrderedHashTable_InvalidTableIndex;
    if (index == (uint32_t)JSOrderedHashTable_InvalidTableIndex)
        return false;
    if (value)
        *value = isMap ? storage->values[index + 1] : ValueUndefined;
    return true;
}
static bool js_map_put(JSContext *ctx, JSObject *p, const JSMapKey *key, JSValueConst value)
{
    if (!js_map_is_weak(p))
        return JSOrderedHashTable_addNormalized(ctx, js_map_table(p), key->value, value, key->hash);
    JSCell *cell = JSValue_asCell(key->value);
    WeakMapImpl_add(JS_GetRuntime(ctx), (WeakMapImpl *)(void *)p, cell, value, jsWeakMapHash(cell));
    return true;
}
static inline int js_map_remove(JSContext *ctx, JSObject *p, const JSMapKey *key)
{
    bool removed;
    if (js_map_is_weak(p))
        return key->value != ValueEmpty && WeakMapImpl_remove(JS_GetRuntime(ctx), (WeakMapImpl *)(void *)p, JSValue_asCell(key->value));
    return JSOrderedHashTable_removeNormalized(ctx, js_map_table(p), key->value, key->hash, &removed) ? removed : -1;
}
static inline bool js_map_make_empty(JSContext *ctx, JSObject *p) { return JSOrderedHashTable_clear(ctx, js_map_table(p)); }

static JSValue js_set_copy(JSContext *ctx, JSObject *from)
{
    Structure *structure = atomic_load_explicit(&ctx->classStructures.of[ClassStructure_Set], memory_order_acquire);
    JSValue made = JS_UNDEFINED;
    if (!structure) {
        made = js_map_new(ctx, JS_UNDEFINED, JS_CLASS_SET);
        if (JS_IsException(made) || !js_map_size(from))
            return made;
        structure = JSCell_structure(JSValue_asCell(made));
    }
    JSOrderedHashTable *copy = JSOrderedHashTable_clone(ctx, js_map_table(from), structure);
    JS_FreeValue(ctx, made);
    return copy ? js_dup(JSValue_fromCell(&copy->object.cell)) : JS_EXCEPTION;
}

typedef struct JSMapWalk { JSObject *map; JSCellButterfly *storage; uint32_t entry; } JSMapWalk;
static inline void js_map_walk_begin(JSMapWalk *walk, JSObject *p) { *walk = (JSMapWalk){ p, js_map_table(p)->storage, 0 }; }
static bool js_map_walk_next(JSContext *ctx, JSMapWalk *walk, JSValueConst *key, JSValueConst *value)
{
    if (!walk->storage)
        return false;
    OrderedHashTableStep step = JSOrderedHashTable_transitAndNext(JS_GetRuntime(ctx), walk->storage, walk->map->cell.type == JSMapType, walk->entry);
    walk->storage = step.storage;
    if (!step.storage)
        return false;
    walk->entry = step.entry + 1;
    *key = step.key;
    *value = step.value;
    return true;
}

static JSValue js_map_iterator_new(JSContext *ctx, JSValueConst of, JSIteratorKindEnum kind, int magic)
{
    const RealmIteration *realm = &ctx->iteration;
    IterationKind as = kind == JS_ITERATOR_KIND_KEY ? IterationKind_Keys : kind == JS_ITERATOR_KIND_VALUE ? IterationKind_Values : IterationKind_Entries;
    JSObject *map = (JSObject *)(void *)JSValue_asCell(of);
    JSObject *made = magic ? JSSetIterator_create(JS_GetRuntime(ctx), realm->setIteratorStructure, map, ValueEmpty, as) : JSMapIterator_create(JS_GetRuntime(ctx), realm->mapIteratorStructure, map, ValueEmpty, as);
    return js_dup(JSValue_fromCell(&made->cell));
}
static inline int js_map_iterator_step(JSContext *ctx, JSValueConst iterator, int magic, JSIteratorKindEnum *kind, JSValueConst *key, JSValueConst *value)
{
    if (!JSValue_isCell(iterator) || iterator == ValueEmpty || JSValue_asCell(iterator)->type != (magic ? JSSetIteratorType : JSMapIteratorType)) {
        JS_ThrowTypeErrorInvalidClass(ctx, JS_CLASS_MAP_ITERATOR + magic);
        return -1;
    }
    JSObject *it = (JSObject *)(void *)JSValue_asCell(iterator);
    const JSInternalFieldObject *fields = (const JSInternalFieldObject *)(const void *)it;
    if (JSInternalFieldObject_get(fields, JSMapIterator_Storage) == JSValue_fromCell(VM_orderedHashTableSentinel(JS_GetRuntime(ctx))))
        return 0;
    uint32_t size = js_map_size((JSObject *)(void *)JSValue_asCell(JSInternalFieldObject_get(fields, JSMapIterator_IteratedObject)));
    if (size >= 0x10000 && js_poll_interrupts(ctx))
        return -1;
    if (!JSMapIterator_nextKeyValue(JS_GetRuntime(ctx), it, key, value)) {
        js_count_quietly(ctx, size);
        return 0;
    }
    int32_t as = JSValue_asInt32(JSInternalFieldObject_get(fields, JSMapIterator_Kind));
    *kind = as == IterationKind_Keys ? JS_ITERATOR_KIND_KEY : as == IterationKind_Values ? JS_ITERATOR_KIND_VALUE : JS_ITERATOR_KIND_KEY_AND_VALUE;
    return 1;
}
#endif
