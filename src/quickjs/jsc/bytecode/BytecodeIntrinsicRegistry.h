/// The registry of private names. After bytecode/BytecodeIntrinsicRegistry.h and bytecode/LinkTimeConstant.h of JavaScriptCore (two-clause BSD).
///
/// In a library script `@argument(0)` is no call and `@iterationKindKey` no variable: the generator asks here what the name stands for. It may be an instruction sequence that the generator writes,
/// a value that is the same in every realm, or an object of the realm (LinkTimeConstant): bytecode holds its number, and each CodeBlock puts the object of its own realm in when it is linked
/// (SourceCodeRepresentation_LinkTimeConstant). No layout and no value of the engine stands here, so both cores can read it.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "jsc/bytecode/intrinsic_names.def"

#define NAME_OF(name) BytecodeIntrinsic_##name,
typedef enum BytecodeIntrinsic {
    FOR_EACH_BYTECODE_INTRINSIC_FUNCTION(NAME_OF)
    numberOfBytecodeIntrinsicFunctions
} BytecodeIntrinsic;
#undef NAME_OF
#define NAME_OF(name) BytecodeIntrinsicConstant_##name,
typedef enum BytecodeIntrinsicConstant {
    FOR_EACH_BYTECODE_INTRINSIC_CONSTANT(NAME_OF)
    numberOfBytecodeIntrinsicConstants
} BytecodeIntrinsicConstant;
#undef NAME_OF
#define NAME_OF(name) LinkTimeConstant_##name,
typedef enum LinkTimeConstant {
    FOR_EACH_LINK_TIME_CONSTANT(NAME_OF)
    numberOfLinkTimeConstants
} LinkTimeConstant;
#undef NAME_OF

typedef enum BytecodeIntrinsicType { BytecodeIntrinsicType_Function, BytecodeIntrinsicType_Constant, BytecodeIntrinsicType_LinkTimeConstant } BytecodeIntrinsicType;
/// `index` counts in the enum that `type` names.
typedef struct BytecodeIntrinsicEntry { uint8_t type; uint8_t index; } BytecodeIntrinsicEntry;
/// One for each runtime. It never changes after its birth, so a compiler thread may ask it.
enum { BytecodeIntrinsicRegistry_size = 512 };
typedef struct BytecodeIntrinsicRegistry { uint16_t places[BytecodeIntrinsicRegistry_size]; } BytecodeIntrinsicRegistry;

typedef enum BytecodeIntrinsicValueKind {
    BytecodeIntrinsicValue_Undefined, BytecodeIntrinsicValue_Number, BytecodeIntrinsicValue_OrderedHashTableSentinel,
    /// Nobody has laid out the object yet whose fields the name counts. A generator that meets it stops.
    BytecodeIntrinsicValue_NotLaidOut
} BytecodeIntrinsicValueKind;
typedef struct BytecodeIntrinsicValue { BytecodeIntrinsicValueKind kind; double number; } BytecodeIntrinsicValue;

void BytecodeIntrinsicRegistry_initialize(BytecodeIntrinsicRegistry *registry);
/// `name` without its `@`. Only the reader of library scripts may ask: `@` is an error in every other text. False: the private name stands for nothing but itself.
bool BytecodeIntrinsicRegistry_lookup(const BytecodeIntrinsicRegistry *registry, const char *name, size_t length, BytecodeIntrinsicEntry *entry);
BytecodeIntrinsicValue BytecodeIntrinsicConstant_value(BytecodeIntrinsicConstant constant);
const char *BytecodeIntrinsicEntry_name(BytecodeIntrinsicEntry entry);
const char *LinkTimeConstant_name(LinkTimeConstant constant);
