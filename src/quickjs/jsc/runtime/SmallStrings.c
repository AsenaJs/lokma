/// After runtime/SmallStrings.h and SmallStrings.cpp (BSD): the empty text, the 256 of one letter, and those that typeof and Object.prototype.toString give. They live as long as the runtime.
#include "JSString.h"
#include "dfg_abstract.h"
#include <stdlib.h>

static JSString *tryMake(VM *vm, StringView letters)
{
    StringImpl *impl = AtomStringImpl_add(VM_atomStringTable(vm), letters);
    return impl ? JSString_create(vm, impl) : NULL;
}

bool SmallStrings_tryInitializeCommonStrings(VM *vm, SmallStrings *s)
{
    Heap_incrementDeferralDepth(vm);
    s->needsToBeVisited = true;
    bool ok = (s->emptyString = tryMake(vm, (StringView){ "", 0, true })) != NULL;
    for (uint32_t i = 0; ok && i < singleCharacterStringCount; i++) {
        Latin1Character c = (Latin1Character)i;
        ok = (s->singleCharacterStrings[i] = tryMake(vm, (StringView){ &c, 1, true })) != NULL;
    }
#define X(name, text) if (ok) ok = (s->name##String = tryMake(vm, (StringView){ text, sizeof text - 1, true })) != NULL;
    JSC_COMMON_STRINGS_EACH_NAME(X)
#undef X
    if (!ok)
        *s = (SmallStrings){ 0 };
    Heap_decrementDeferralDepthAndGCIfNeeded(vm);
    return ok;
}

void SmallStrings_initializeCommonStrings(VM *vm, SmallStrings *s)
{
    if (!SmallStrings_tryInitializeCommonStrings(vm, s))
        crashBecauseMemoryIsExhausted("the small strings");
}

void SmallStrings_visitStrongReferences(SmallStrings *s, SlotVisitor *v)
{
    if (!s->emptyString)
        return;
    s->needsToBeVisited = false;
    SlotVisitor_appendCell(v, s->emptyString);
    for (uint32_t i = 0; i < singleCharacterStringCount; i++)
        SlotVisitor_appendCell(v, s->singleCharacterStrings[i]);
#define X(name, text) SlotVisitor_appendCell(v, s->name##String);
    JSC_COMMON_STRINGS_EACH_NAME(X)
#undef X
}

JSString *SmallStrings_typeString(const SmallStrings *s, const char *typeOf)
{
#define X(name, text) if (!strcmp(typeOf, text)) return s->name##String;
    JSC_COMMON_STRINGS_EACH_NAME(X)
#undef X
    return NULL;
}

JSString *VM_typeofString(VM *vm, TypeofType type)
{
    const SmallStrings *s = &VM_texts(vm)->smallStrings;
    switch (type) {
    case TypeofType_Undefined: return s->undefinedString;
    case TypeofType_BigInt: return s->bigintString;
    case TypeofType_Boolean: return s->booleanString;
    case TypeofType_Number: return s->numberString;
    case TypeofType_String: return s->stringString;
    case TypeofType_Symbol: return s->symbolString;
    case TypeofType_Object: return s->objectString;
    case TypeofType_Function: return s->functionString;
    }
    abort();
}
