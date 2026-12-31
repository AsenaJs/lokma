/// RegExpObject: birth, `lastIndex`, exec. RegExpObject.* of JavaScriptCore (LGPL licence) was not read: written from our own description, and the text of ECMAScript. `lastIndex` as a property is in
/// ClassPropertyMethods.c.
#include "RegExpInternals.h"
#define DEF(name, text) JS_ATOM_##name,
enum { JS_ATOM_nullForRegExp,
#include "quickjs-atom.h"
};
#undef DEF
#include "ClassTable.h"
#include "StructureCache.h"

void JSObject_visitChildren(JSCell *cell, SlotVisitor *v);
void RegExpObject_visitChildren(JSCell *cell, SlotVisitor *v)
{
    const RegExpObject *o = (const RegExpObject *)(const void *)cell;
    JSObject_visitChildren(cell, v);
    SlotVisitor_appendCell(v, RegExpObject_regExp(o));
    SlotVisitor_append(v, (JSValue)o->lastIndex);
}
JSObject *RegExpObject_create(VM *vm, Structure *structure, RegExp *r, bool areLegacyFeaturesEnabled)
{
    RegExpObject *o = Heap_allocate(vm, sizeof *o, (CellAttributes){ DoesNotNeedDestruction, HeapCell_JSCell }, AllocationFailureMode_Assert);
    o->object.butterfly = NULL;
    o->regExpAndFlags = (uintptr_t)r | (areLegacyFeaturesEnabled ? 0 : RegExpObject_legacyFeaturesDisabledFlag);
    o->lastIndex = (EncodedJSValue)JSValue_fromInt32(0);
    JSCell_initialize(&o->object.cell, structure);
    return JSCell_finishCreation(vm, &o->object);
}
/// `new_reg_exp` of all tiers: the constant is the RegExp itself.
JSObject *JSRegExpObject_create(VM *vm, Structure *structure, JSCell *regExp, bool areLegacyFeaturesEnabled) { return RegExpObject_create(vm, structure, (RegExp *)(void *)regExp, areLegacyFeaturesEnabled); }
Structure *JSGlobalObject_regExpStructure(JSGlobalObject *ctx)
{
    if (!ctx->regExpStructure) {
        const ClassTableEntry *entry = ClassTable_entry(&ctx->rt->classes, JS_CLASS_REGEXP);
        ctx->regExpStructure = StructureCache_structureFor(ctx->rt, ctx, (JSObject *)(void *)JSValue_asCell(ctx->class_proto[JS_CLASS_REGEXP]), entry->typeInfo, entry->info, 0, 0, NULL);
        Heap_writeBarrierOwner(ctx->rt, JSGlobalObject_cell(ctx));
    }
    return ctx->regExpStructure;
}

bool RegExpObject_setLastIndex(JSGlobalObject *ctx, RegExpObject *o, uint32_t lastIndex)
{
    if (RegExpObject_lastIndexIsWritable(o)) {
        o->lastIndex = (EncodedJSValue)JSValue_fromInt32((int32_t)lastIndex);
        return true;
    }
    return JS_SetProperty(ctx, JSValue_fromCell(o), JS_ATOM_lastIndex, JSValue_fromInt32((int32_t)lastIndex)) >= 0;
}
uint32_t RegExp_advance(const RegExp *r, const StringImpl *text, uint32_t index)
{
    const uint16_t *letters = text->data;
    if (!RegExp_eitherUnicode(r) || StringImpl_is8Bit(text) || index + 1 >= text->length)
        return index + 1;
    return index + ((letters[index] & 0xfc00) == 0xd800 && (letters[index + 1] & 0xfc00) == 0xdc00 ? 2 : 1);
}

bool RegExpObject_match(JSGlobalObject *ctx, RegExpObject *o, JSString *text, int32_t **ovector, MatchResult *result)
{
    *result = (MatchResult){ JSRegExpNoMatch, 0 };
    if (!JSString_value(ctx, text))
        return false;
    double lastIndex;
    JSValue last = (JSValue)o->lastIndex;
    if (JSValue_isInt32(last))
        lastIndex = JSValue_asInt32(last);
    else if (JS_ToFloat64(ctx, &lastIndex, last) < 0)
        return false;
    if (!(lastIndex >= 1))
        lastIndex = 0;
    RegExp *r = RegExpObject_regExp(o);
    const bool moves = RegExp_globalOrSticky(r);
    if (!moves)
        lastIndex = 0;
    if (lastIndex <= JSString_length(text)) {
        if (ovector)
            *result = RegExp_matchWithGroups(ctx, r, text, (uint32_t)lastIndex, *ovector = r->ovector);
        else
            *result = RegExp_match(ctx, r, text, (uint32_t)lastIndex);
        if (JS_HasException(ctx))
            return false;
    }
    const bool found = result->start != JSRegExpNoMatch;
    if (found && !ovector)
        RegExpCachedResult_record(ctx, r, text, *result, false);
    if (moves && !RegExpObject_setLastIndex(ctx, o, found ? (uint32_t)result->end : 0))
        return false;
    if (found && ovector)
        RegExpCachedResult_record(ctx, r, text, *result, false);
    return true;
}
JSValue RegExpObject_exec(JSGlobalObject *ctx, RegExpObject *o, JSString *text)
{
    MatchResult result;
    int32_t *ovector = NULL;
    if (!RegExpObject_match(ctx, o, text, &ovector, &result))
        return ValueException;
    if (result.start == JSRegExpNoMatch)
        return ValueNull;
    JSObject *list = createRegExpMatchesArray(ctx, text, JSGlobalObject_regExpCachedResult(ctx)->lastRegExp, result, ovector);
    return list ? JSValue_fromCell(list) : ValueException;
}
