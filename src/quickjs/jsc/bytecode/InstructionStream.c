/// Follows bytecode/InstructionStream.h, Instruction.h and Fits.h of JavaScriptCore (BSD): how an instruction lies in memory.
#include "bytecode.h"
#include "profile.h"
#include <assert.h>
#include <stdlib.h>

/// The operands that the stream holds in another form than the decoded one.
typedef enum OperandEncoding { OperandEncoding_Letter, OperandEncoding_GetPutInfo, OperandEncoding_OperandTypes } OperandEncoding;

enum { getPutInfoNarrowResolveTypeMax = 1 << 4, getPutInfoNarrowInitializationModeMax = 1 << 2, getPutInfoNarrowResolveModeMax = 1 << 1, getPutInfoNarrowStrictBit = 1 << 7 };
enum { operandTypesNarrowWidth = 4, operandTypesNarrowMax = (1 << operandTypesNarrowWidth) - 1, operandTypesUnknown = 0x7e };

static OperandEncoding encodingOf(OpcodeID op, uint32_t operand) {
    if (operand == 3 && (op == op_get_from_scope || op == op_put_to_scope))
        return OperandEncoding_GetPutInfo;
    if (operand == 4 && (op == op_add || op == op_mul || op == op_div || op == op_sub || op == op_bitand || op == op_bitor || op == op_bitxor))
        return OperandEncoding_OperandTypes;
    return OperandEncoding_Letter;
}

static bool isRegisterLetter(char letter) { return letter == 'r' || letter == 'w' || letter == 'x' || letter == 's'; }
static bool isSignedLetter(char letter) { return letter == 'i' || letter == 'j'; }

static int32_t signedMinimum(uint32_t width) { return width == 1 ? INT8_MIN : width == 2 ? INT16_MIN : INT32_MIN; }
static int32_t signedMaximum(uint32_t width) { return width == 1 ? INT8_MAX : width == 2 ? INT16_MAX : INT32_MAX; }
static uint32_t unsignedMaximum(uint32_t width) { return width == 1 ? UINT8_MAX : width == 2 ? UINT16_MAX : UINT32_MAX; }
static int32_t firstConstantIndex(uint32_t width) { return width == 1 ? FirstConstantRegisterIndex8 : width == 2 ? FirstConstantRegisterIndex16 : FirstConstantRegisterIndex; }

/// Fits<T, size>::check and ::convert: false if the value has no form in this width.
static bool fit(char letter, OperandEncoding encoding, int32_t value, uint32_t width, uint32_t *stored) {
    if (encoding == OperandEncoding_GetPutInfo) {
        uint32_t info = (uint32_t)value;
        if (width == 4) {
            *stored = info;
            return true;
        }
        uint32_t resolveType = info & GetPutInfo_typeBits, initializationMode = (info & GetPutInfo_initializationBits) >> GetPutInfo_initializationShift, resolveMode = (info & GetPutInfo_modeBits) >> GetPutInfo_modeShift;
        if (resolveType >= getPutInfoNarrowResolveTypeMax || initializationMode >= getPutInfoNarrowInitializationModeMax || resolveMode >= getPutInfoNarrowResolveModeMax)
            return false;
        *stored = (info & GetPutInfo_isStrictBit ? getPutInfoNarrowStrictBit : 0) | resolveType << 3 | initializationMode << 1 | resolveMode;
        return true;
    }
    if (encoding == OperandEncoding_OperandTypes) {
        uint32_t types = (uint32_t)value;
        if (width == 1) {
            uint32_t first = types & 0xff, second = types >> 8 & 0xff;
            if (!first || !second)
                return false;
            if (first == operandTypesUnknown)
                first = 0;
            if (second == operandTypesUnknown)
                second = 0;
            if (first > operandTypesNarrowMax || second > operandTypesNarrowMax)
                return false;
            *stored = first << operandTypesNarrowWidth | second;
            return true;
        }
        *stored = types;
        return true;
    }
    if (isRegisterLetter(letter)) {
        VirtualRegister r = value;
        if (width == 4) {
            *stored = (uint32_t)r;
            return true;
        }
        if (VirtualRegister_isConstant(r)) {
            uint32_t index = VirtualRegister_toConstantIndex(r);
            if (index > (uint32_t)(signedMaximum(width) - firstConstantIndex(width)))
                return false;
            *stored = (uint32_t)firstConstantIndex(width) + index;
            return true;
        }
        if (r < signedMinimum(width) || r >= firstConstantIndex(width))
            return false;
        *stored = (uint32_t)r;
        return true;
    }
    if (isSignedLetter(letter)) {
        if (value < signedMinimum(width) || value > signedMaximum(width))
            return false;
    } else if ((uint32_t)value > unsignedMaximum(width))
        return false;
    *stored = (uint32_t)value;
    return true;
}

static int32_t unfit(char letter, OperandEncoding encoding, uint32_t stored, uint32_t width) {
    if (encoding == OperandEncoding_GetPutInfo) {
        if (width == 4)
            return (int32_t)stored;
        uint32_t resolveType = stored >> 3 & (getPutInfoNarrowResolveTypeMax - 1), initializationMode = stored >> 1 & (getPutInfoNarrowInitializationModeMax - 1), resolveMode = stored & (getPutInfoNarrowResolveModeMax - 1);
        return (int32_t)((stored & getPutInfoNarrowStrictBit ? (uint32_t)GetPutInfo_isStrictBit : 0) | resolveMode << GetPutInfo_modeShift | initializationMode << GetPutInfo_initializationShift | resolveType);
    }
    if (encoding == OperandEncoding_OperandTypes) {
        if (width != 1)
            return (int32_t)stored;
        uint32_t first = stored >> operandTypesNarrowWidth, second = stored & operandTypesNarrowMax;
        if (!first)
            first = operandTypesUnknown;
        if (!second)
            second = operandTypesUnknown;
        return (int32_t)(first | second << 8);
    }
    int32_t signedValue = width == 1 ? (int8_t)stored : width == 2 ? (int16_t)stored : (int32_t)stored;
    if (isRegisterLetter(letter)) {
        if (width != 4 && signedValue >= firstConstantIndex(width))
            return signedValue - firstConstantIndex(width) + FirstConstantRegisterIndex;
        return signedValue;
    }
    if (isSignedLetter(letter))
        return signedValue;
    return (int32_t)stored;
}

static uint32_t loadOperand(const uint8_t *from, uint32_t width) {
    if (width == 1)
        return *from;
    if (width == 2) {
        uint16_t half;
        memcpy(&half, from, 2);
        return half;
    }
    uint32_t word;
    memcpy(&word, from, 4);
    return word;
}

static void storeOperand(uint8_t *to, uint32_t value, uint32_t width) {
    if (width == 1) {
        *to = (uint8_t)value;
        return;
    }
    if (width == 2) {
        uint16_t half = (uint16_t)value;
        memcpy(to, &half, 2);
        return;
    }
    memcpy(to, &value, 4);
}

static bool hasMetadata(OpcodeID op) { return op < numberOfBytecodesWithMetadata; }

static uint32_t letterCount(OpcodeID op) { return (uint32_t)strlen(opcodeTraits[op].operands); }

static char letterOf(OpcodeID op, uint32_t operand) { return operand < letterCount(op) ? opcodeTraits[op].operands[operand] : 'm'; }

JSInstruction JSInstructionStream_at(const uint8_t *instructions, uint32_t offset) {
    const uint8_t *at = instructions + offset;
    uint32_t width = 1, prefix = 0;
    if (at[0] == op_wide16 || at[0] == op_wide32) {
        width = at[0] == op_wide16 ? 2 : 4;
        prefix = 1;
    }
    OpcodeID op = (OpcodeID)at[prefix];
    assert(op < numOpcodeIDs);
    JSInstruction i = { .opcodeID = (uint8_t)op, .width = (uint8_t)width, .operandCount = (uint8_t)letterCount(op), .metadataID = -1 };
    const uint8_t *operands = at + prefix + 1;
    for (uint32_t k = 0; k < i.operandCount; k++)
        i.operands[k] = unfit(letterOf(op, k), encodingOf(op, k), loadOperand(operands + k * width, width), width);
    uint32_t count = i.operandCount;
    if (hasMetadata(op))
        i.metadataID = (int32_t)loadOperand(operands + count++ * width, width);
    i.size = (uint8_t)(prefix + 1 + count * width);
    return i;
}

void JSInstructionStreamWriter_begin(JSInstructionStreamWriter *w, Arena *arena) { *w = (JSInstructionStreamWriter){ .arena = arena }; }

static uint8_t *reserve(JSInstructionStreamWriter *w, uint32_t bytes) {
    assert(!w->finalized);
    if (w->position + bytes > w->capacity)
        w->buffer = Vector_grow(w->arena, w->buffer, &w->capacity, w->position + bytes, 1);
    uint8_t *result = w->buffer + w->position;
    w->position += bytes;
    if (w->position > w->size)
        w->size = w->position;
    return result;
}

uint32_t JSInstructionStreamWriter_emit(JSInstructionStreamWriter *w, OpcodeID op, uint32_t operandCount, const int32_t *operands) { return JSInstructionStreamWriter_emitWithSmallestSizeRequirement(w, 1, op, operandCount, operands); }

uint32_t JSInstructionStreamWriter_emitWithSmallestSizeRequirement(JSInstructionStreamWriter *w, uint32_t width, OpcodeID op, uint32_t operandCount, const int32_t *operands) {
    assert(width == 1 || width == 2 || width == 4);
    assert(op < numOpcodeIDs && op != op_wide16 && op != op_wide32);
    assert(operandCount == letterCount(op) + hasMetadata(op) && operandCount <= maxOpcodeOperands + 1);
    uint32_t stored[maxOpcodeOperands + 1];
    for (;;) {
        uint32_t k = 0;
        while (k < operandCount && fit(letterOf(op, k), encodingOf(op, k), operands[k], width, &stored[k]))
            k++;
        if (k == operandCount)
            break;
        assert(width < 4);
        width *= 2;
    }
    uint32_t offset = w->position, prefix = width != 1;
    uint8_t *to = reserve(w, prefix + 1 + operandCount * width);
    if (prefix)
        *to++ = width == 2 ? op_wide16 : op_wide32;
    *to++ = (uint8_t)op;
    for (uint32_t k = 0; k < operandCount; k++)
        storeOperand(to + k * width, stored[k], width);
    return offset;
}

void JSInstructionStreamWriter_rewind(JSInstructionStreamWriter *w, uint32_t offset) {
    assert(!w->finalized && offset < w->size);
    w->size = w->position = offset;
}

bool JSInstructionStreamWriter_setOperand(JSInstructionStreamWriter *w, uint32_t offset, uint32_t operand, int32_t value) {
    assert(!w->finalized && offset < w->size);
    JSInstruction i = JSInstructionStream_at(w->buffer, offset);
    OpcodeID op = (OpcodeID)i.opcodeID;
    assert(operand < i.operandCount + (uint32_t)hasMetadata(op));
    uint32_t stored;
    if (!fit(letterOf(op, operand), encodingOf(op, operand), value, i.width, &stored))
        return false;
    storeOperand(w->buffer + offset + (i.width != 1) + 1 + operand * i.width, stored, i.width);
    return true;
}

uint8_t *JSInstructionStreamWriter_finalize(JSInstructionStreamWriter *w, uint32_t *size) {
    assert(!w->finalized);
    w->finalized = true;
    uint8_t *copy = malloc(w->size ? w->size : 1);
    if (!copy)
        crashBecauseMemoryIsExhausted("instructions");
    if (w->size)
        memcpy(copy, w->buffer, w->size);
    *size = w->size;
    return copy;
}
