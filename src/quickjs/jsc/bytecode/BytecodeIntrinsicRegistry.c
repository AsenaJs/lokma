/// After bytecode/BytecodeIntrinsicRegistry.cpp and bytecode/LinkTimeConstant.cpp of JavaScriptCore (two-clause BSD).
#include "jsc/bytecode/BytecodeIntrinsicRegistry.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "value.h"
#include "layout.h"
#include "jsc/runtime/JSPromise.h"

#define NAME_OF(name) #name,
static const char *const functionNames[] = { FOR_EACH_BYTECODE_INTRINSIC_FUNCTION(NAME_OF) };
static const char *const constantNames[] = { FOR_EACH_BYTECODE_INTRINSIC_CONSTANT(NAME_OF) };
static const char *const linkTimeConstantNames[] = { FOR_EACH_LINK_TIME_CONSTANT(NAME_OF) };
#undef NAME_OF
static_assert(numberOfBytecodeIntrinsicFunctions <= 256 && numberOfBytecodeIntrinsicConstants <= 256 && numberOfLinkTimeConstants <= 256, "BytecodeIntrinsicEntry.index is a byte");
static_assert(2 * (numberOfBytecodeIntrinsicFunctions + numberOfBytecodeIntrinsicConstants + numberOfLinkTimeConstants) <= BytecodeIntrinsicRegistry_size, "half of the table stays empty");

static uint32_t hashOf(const char *name, size_t length)
{
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < length; i++)
        hash = (hash ^ (uint8_t)name[i]) * 16777619u;
    return (hash ^ hash >> 15) % BytecodeIntrinsicRegistry_size;
}

static BytecodeIntrinsicEntry entryAt(uint32_t place)
{
    return (BytecodeIntrinsicEntry){ (uint8_t)((place - 1) >> 8), (uint8_t)(place - 1) };
}

const char *LinkTimeConstant_name(LinkTimeConstant constant) { return linkTimeConstantNames[constant]; }

const char *BytecodeIntrinsicEntry_name(BytecodeIntrinsicEntry entry)
{
    switch ((BytecodeIntrinsicType)entry.type) {
    case BytecodeIntrinsicType_Function: return functionNames[entry.index];
    case BytecodeIntrinsicType_Constant: return constantNames[entry.index];
    case BytecodeIntrinsicType_LinkTimeConstant: return linkTimeConstantNames[entry.index];
    }
    abort();
}

/// The place of the name, or the empty one where it would stand.
static uint32_t findPlace(const BytecodeIntrinsicRegistry *registry, const char *name, size_t length)
{
    uint32_t place = hashOf(name, length);
    while (registry->places[place]) {
        const char *other = BytecodeIntrinsicEntry_name(entryAt(registry->places[place]));
        if (!strncmp(other, name, length) && !other[length])
            break;
        place = (place + 1) % BytecodeIntrinsicRegistry_size;
    }
    return place;
}

/// The first one stays, as in m_bytecodeIntrinsicMap: `@isConstructor(x)` is an instruction, though there is an object of that name.
static void add(BytecodeIntrinsicRegistry *registry, BytecodeIntrinsicType type, uint32_t index, const char *name)
{
    uint32_t place = findPlace(registry, name, strlen(name));
    if (!registry->places[place])
        registry->places[place] = (uint16_t)((type << 8 | index) + 1);
}

void BytecodeIntrinsicRegistry_initialize(BytecodeIntrinsicRegistry *registry)
{
    memset(registry, 0, sizeof *registry);
    for (uint32_t i = 0; i < numberOfBytecodeIntrinsicFunctions; i++)
        add(registry, BytecodeIntrinsicType_Function, i, functionNames[i]);
    for (uint32_t i = 0; i < numberOfBytecodeIntrinsicConstants; i++)
        add(registry, BytecodeIntrinsicType_Constant, i, constantNames[i]);
    for (uint32_t i = 0; i < numberOfLinkTimeConstants; i++)
        add(registry, BytecodeIntrinsicType_LinkTimeConstant, i, linkTimeConstantNames[i]);
}

bool BytecodeIntrinsicRegistry_lookup(const BytecodeIntrinsicRegistry *registry, const char *name, size_t length, BytecodeIntrinsicEntry *entry)
{
    if (!name || !length)
        return false;
    uint32_t place = registry->places[findPlace(registry, name, length)];
    if (!place)
        return false;
    *entry = entryAt(place);
    return true;
}

static BytecodeIntrinsicValue number(double value) { return (BytecodeIntrinsicValue){ BytecodeIntrinsicValue_Number, value }; }

BytecodeIntrinsicValue BytecodeIntrinsicConstant_value(BytecodeIntrinsicConstant constant)
{
    switch (constant) {
    case BytecodeIntrinsicConstant_undefined: return (BytecodeIntrinsicValue){ BytecodeIntrinsicValue_Undefined, 0 };
    case BytecodeIntrinsicConstant_Infinity: return number(INFINITY);
    case BytecodeIntrinsicConstant_iterationKindKey: return number(IterationKind_Keys);
    case BytecodeIntrinsicConstant_iterationKindValue: return number(IterationKind_Values);
    case BytecodeIntrinsicConstant_iterationKindEntries: return number(IterationKind_Entries);
    case BytecodeIntrinsicConstant_MAX_ARRAY_INDEX: return number(0xfffffffeu);
    case BytecodeIntrinsicConstant_MAX_STRING_LENGTH: return number((1 << 30) - 1);
    case BytecodeIntrinsicConstant_MAX_SAFE_INTEGER: return number(9007199254740991.0);
    case BytecodeIntrinsicConstant_proxyFieldTarget: return number(ProxyObject_Target);
    case BytecodeIntrinsicConstant_proxyFieldHandler: return number(ProxyObject_Handler);
    case BytecodeIntrinsicConstant_generatorFieldState: return number(JSGenerator_State);
    case BytecodeIntrinsicConstant_generatorFieldNext: return number(JSGenerator_Next);
    case BytecodeIntrinsicConstant_generatorFieldThis: return number(JSGenerator_This);
    case BytecodeIntrinsicConstant_GeneratorResumeModeNormal: return number(JSGenerator_NormalMode);
    case BytecodeIntrinsicConstant_GeneratorResumeModeReturn: return number(JSGenerator_ReturnMode);
    case BytecodeIntrinsicConstant_GeneratorStateCompleted: return number(JSGenerator_Completed);
    case BytecodeIntrinsicConstant_GeneratorStateExecuting: return number(JSGenerator_Executing);
    case BytecodeIntrinsicConstant_GeneratorStateInit: return number(JSGenerator_Init);
    case BytecodeIntrinsicConstant_iteratorHelperFieldGenerator: return number(JSIteratorHelper_Generator);
    case BytecodeIntrinsicConstant_iteratorHelperFieldUnderlyingIterator: return number(JSIteratorHelper_UnderlyingIterator);
    case BytecodeIntrinsicConstant_arrayIteratorFieldIndex: return number(JSArrayIterator_Index);
    case BytecodeIntrinsicConstant_arrayIteratorFieldIteratedObject: return number(JSArrayIterator_IteratedObject);
    case BytecodeIntrinsicConstant_arrayIteratorFieldKind: return number(JSArrayIterator_Kind);
    case BytecodeIntrinsicConstant_wrapForValidIteratorFieldIteratedIterator: return number(JSWrapForValidIterator_IteratedIterator);
    case BytecodeIntrinsicConstant_wrapForValidIteratorFieldIteratedNextMethod: return number(JSWrapForValidIterator_IteratedNextMethod);
    case BytecodeIntrinsicConstant_disposableStackFieldState:
    case BytecodeIntrinsicConstant_asyncDisposableStackFieldState: return number(JSDisposableStack_State);
    case BytecodeIntrinsicConstant_disposableStackFieldCapability:
    case BytecodeIntrinsicConstant_asyncDisposableStackFieldCapability: return number(JSDisposableStack_Capability);
    case BytecodeIntrinsicConstant_InternalMicrotaskAsyncFromSyncIteratorContinue: return number(InternalMicrotask_AsyncFromSyncIteratorContinue);
    case BytecodeIntrinsicConstant_InternalMicrotaskAsyncFromSyncIteratorDone: return number(InternalMicrotask_AsyncFromSyncIteratorDone);
    case BytecodeIntrinsicConstant_orderedHashTableSentinel: return (BytecodeIntrinsicValue){ BytecodeIntrinsicValue_OrderedHashTableSentinel, 0 };
    case BytecodeIntrinsicConstant_ModuleFetch:
    case BytecodeIntrinsicConstant_ModuleTranslate:
    case BytecodeIntrinsicConstant_ModuleInstantiate:
    case BytecodeIntrinsicConstant_ModuleSatisfy:
    case BytecodeIntrinsicConstant_ModuleLink:
    case BytecodeIntrinsicConstant_ModuleReady:
    case BytecodeIntrinsicConstant_DisposableStackStatePending:
    case BytecodeIntrinsicConstant_DisposableStackStateDisposed:
    case BytecodeIntrinsicConstant_AsyncDisposableStackStatePending:
    case BytecodeIntrinsicConstant_AsyncDisposableStackStateDisposed:
        return (BytecodeIntrinsicValue){ BytecodeIntrinsicValue_NotLaidOut, 0 };
    case numberOfBytecodeIntrinsicConstants: break;
    }
    abort();
}
