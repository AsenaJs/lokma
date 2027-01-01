/// The list that a match gives: elements are pieces of the text, `index`, `input`, `groups` and `indices` lie at the first places outside of the object, in structures of the realm. After
/// RegExpMatchesArray.cpp of JavaScriptCore (two-clause BSD); RegExpMatchesArray.h (LGPL) was not read.
#include "RegExpInternals.h"
#define DEF(name, text) JS_ATOM_##name,
enum { JS_ATOM_nullForRegExp,
#include "quickjs-atom.h"
};
#undef DEF
#include "doors.h"

enum { groupsOnStack = 32 };

static Structure *structureOf(JSGlobalObject *ctx, Structure **kept, const JSAtom *names, uint32_t count)
{
    Structure *plain = JSGlobalObject_arrayStructureForIndexingTypeDuringAllocation(ctx, IsArray | ContiguousShape);
    if (*kept && Structure_indexingMode(*kept) == Structure_indexingMode(plain))
        return *kept;
    Structure *s = plain;
    for (uint32_t i = 0; i < count; i++) {
        PropertyOffset offset;
        s = Structure_addPropertyTransition(ctx->rt, s, names[i], 0, &offset, PutContext_PutById, NULL);
        ASSERT(offset == firstOutOfLineOffset + (PropertyOffset)i);
    }
    *kept = s;
    Heap_writeBarrier(ctx->rt, JSGlobalObject_cell(ctx), JSValue_fromCell(s));
    return s;
}
static const JSAtom namesOfMatch[] = { JS_ATOM_index, JS_ATOM_input, JS_ATOM_groups, JS_ATOM_indices };
static Structure *matchesStructure(JSGlobalObject *ctx, bool hasIndices)
{
    return structureOf(ctx, hasIndices ? &ctx->regExpMatchesArrayWithIndicesStructure : &ctx->regExpMatchesArrayStructure, namesOfMatch, hasIndices ? 4 : 3);
}
static Structure *indicesStructure(JSGlobalObject *ctx) { return structureOf(ctx, &ctx->regExpMatchesIndicesArrayStructure, namesOfMatch + 2, 1); }

static JSObject *newList(JSGlobalObject *ctx, Structure *s, const JSValue *values, uint32_t length, const JSValue *named, uint32_t countOfNamed)
{
    JSObject *list = JSArray_tryCreateWithValues(ctx, s, values, 1, length);
    if (!list) {
        JS_ThrowOutOfMemory(ctx);
        return NULL;
    }
    for (uint32_t i = 0; i < countOfNamed; i++)
        WriteBarrier_setSlot(ctx->rt, JSObject_locationForOffset(list, firstOutOfLineOffset + (PropertyOffset)i), &list->cell, named[i]);
    return list;
}

static uint32_t groupThatMatched(const struct YarrNamedGroup *name, const int32_t *ovector)
{
    if (name->count == 1)
        return name->parenIndices[0];
    for (uint32_t k = 1; k < name->count; k++)
        if (ovector[2 * name->parenIndices[k]] >= 0)
            return name->parenIndices[k];
    return name->parenIndices[1];
}
JSObject *RegExp_createGroups(JSGlobalObject *ctx, RegExp *r, const JSValue *values, const int32_t *ovector)
{
    struct RegExpRareData *rare = r->rareData;
    const uint32_t count = rare->numberOfNames;
    if (count > groupsOnStack) {
        JSValue made = JS_NewObjectProto(ctx, JS_NULL);
        bool good = !JS_IsException(made);
        for (uint32_t i = 0; good && i < count; i++)
            good = JS_DefinePropertyValue(ctx, made, rare->namedGroupToParenIndices[i].name, JS_DupValue(ctx, values[groupThatMatched(&rare->namedGroupToParenIndices[i], ovector)]), JS_PROP_C_W_E | JS_PROP_THROW) >= 0;
        JS_FreeValue(ctx, made);
        return good ? (JSObject *)(void *)JSValue_asCell(made) : NULL;
    }
    JSValue owned[groupsOnStack];
    if (!rare->cachedGroupsStructure || rare->cachedGroupsStructure->realm != ctx) {
        JSAtom names[groupsOnStack];
        uint32_t attributes[groupsOnStack];
        for (uint32_t i = 0; i < count; i++)
            names[i] = rare->namedGroupToParenIndices[i].name, attributes[i] = JS_PROP_C_W_E;
        Structure *s = js_structure_from_names(ctx, NULL, JS_CLASS_OBJECT, names, attributes, count);
        if (!s)
            return NULL;
        rare->cachedGroupsStructure = s;
        Heap_writeBarrierOwner(ctx->rt, &r->cell);
        js_structure_free(ctx->rt, s);
    }
    for (uint32_t i = 0; i < count; i++)
        owned[i] = JS_DupValue(ctx, values[groupThatMatched(&rare->namedGroupToParenIndices[i], ovector)]);
    JSObject *made = js_new_with(ctx, rare->cachedGroupsStructure, JS_CLASS_OBJECT, owned, count);
    if (made)
        JS_FreeValue(ctx, JSValue_fromCell(made));
    return made;
}

/// Groups that do not fit on the stack: their values lie in a list from their birth on, because the collector does not look into native memory.
static JSObject *holderOf(JSGlobalObject *ctx, uint32_t length)
{
    JSObject *list = JSArray_tryCreate(ctx->rt, JSGlobalObject_arrayStructureForIndexingTypeDuringAllocation(ctx, IsArray | ContiguousShape), length);
    if (!list)
        JS_ThrowOutOfMemory(ctx);
    return list;
}
static bool putInto(JSGlobalObject *ctx, JSObject *holder, JSValue *values, uint32_t i, JSValue v)
{
    if (!holder) {
        values[i] = v;
        return true;
    }
    return JS_DefinePropertyValueUint32(ctx, JSValue_fromCell(holder), i, JS_DupValue(ctx, v), JS_PROP_C_W_E | JS_PROP_THROW) >= 0;
}

static const JSValue *valuesOf(const JSObject *holder) { return JSObject_indexingShape(holder) >= ArrayStorageShape ? Butterfly_arrayStorage(holder->butterfly)->vector : holder->butterfly->contiguous; }

JSObject *createRegExpMatchesArray(JSGlobalObject *ctx, JSString *input, RegExp *r, MatchResult result, const int32_t *from)
{
    VM *vm = ctx->rt;
    const uint32_t count = r->numSubpatterns + 1;
    const bool hasIndices = r->flags & YarrFlag_HasIndices, isLarge = count > groupsOnStack;
    JSValue small[groupsOnStack], pairs[groupsOnStack];
    int32_t smallOvector[2 * groupsOnStack + 2];
    int32_t *ovector = smallOvector;
    JSObject *list = NULL, *holder = NULL, *pairHolder = NULL, *indices = NULL;
    JSValue groups = ValueUndefined, indexGroups = ValueUndefined;
    if (isLarge && !(ovector = malloc(2 * (size_t)count * sizeof *ovector))) {
        JS_ThrowOutOfMemory(ctx);
        return NULL;
    }
    memcpy(ovector, from, 2 * (size_t)count * sizeof *ovector);
    ovector[0] = (int32_t)result.start, ovector[1] = (int32_t)result.end;
    if (isLarge && (!(holder = holderOf(ctx, count)) || (hasIndices && !(pairHolder = holderOf(ctx, count)))))
        goto done;
    for (uint32_t i = 0; i < count; i++) {
        const int32_t start = ovector[2 * i], end = ovector[2 * i + 1];
        const bool took = start >= 0 && end >= start;
        JSValue piece = took ? JSValue_fromCell(jsSubstringOfResolved(vm, input, (uint32_t)start, (uint32_t)(end - start))) : ValueUndefined;
        if (!putInto(ctx, holder, small, i, piece))
            goto done;
        if (!hasIndices)
            continue;
        JSValue pair = ValueUndefined;
        if (took) {
            const JSValue two[] = { JSValue_fromInt32(start), JSValue_fromInt32(end) };
            JSObject *made = JSArray_tryCreateWithValues(ctx, JSGlobalObject_arrayStructureForIndexingTypeDuringAllocation(ctx, IsArray | Int32Shape), two, 1, 2);
            if (!made) {
                JS_ThrowOutOfMemory(ctx);
                goto done;
            }
            pair = JSValue_fromCell(made);
        }
        if (!putInto(ctx, pairHolder, pairs, i, pair))
            goto done;
    }
    const JSValue *values = holder ? valuesOf(holder) : small, *pairValues = pairHolder ? valuesOf(pairHolder) : pairs;
    if (r->rareData) {
        JSObject *g = RegExp_createGroups(ctx, r, values, ovector), *n = g && hasIndices ? RegExp_createGroups(ctx, r, pairValues, ovector) : NULL;
        if (!g || (hasIndices && !n))
            goto done;
        groups = JSValue_fromCell(g);
        if (n)
            indexGroups = JSValue_fromCell(n);
    }
    if (hasIndices && !(indices = newList(ctx, indicesStructure(ctx), pairValues, count, &indexGroups, 1)))
        goto done;
    const JSValue named[] = { JSValue_fromInt32((int32_t)result.start), JSValue_fromCell(input), groups, hasIndices ? JSValue_fromCell(indices) : ValueUndefined };
    list = newList(ctx, matchesStructure(ctx, hasIndices), values, count, named, hasIndices ? 4 : 3);
done:
    if (isLarge)
        free(ovector);
    ensureStillAlive(holder);
    ensureStillAlive(pairHolder);
    ensureStillAlive(input);
    ensureStillAlive(r);
    return list;
}

JSObject *createEmptyRegExpMatchesArray(JSGlobalObject *ctx, JSString *input, RegExp *r)
{
    const JSValue empty = JSValue_fromCell(jsEmptyString(ctx->rt)), named[] = { JSValue_fromInt32(-1), JSValue_fromCell(input), ValueUndefined };
    (void)r;
    return newList(ctx, matchesStructure(ctx, false), &empty, 1, named, 3);
}
