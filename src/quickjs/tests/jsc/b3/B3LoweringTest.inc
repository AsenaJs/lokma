/// The body of B3LoweringTest.h, for the one file of a test program that includes it.
#include "operations.h"

bool testHasRounding = true, testHasLSE = true;
uint32_t CPUFeatures_supported(void) { return (testHasRounding ? CPU_SSE4_1 : 0) | (testHasLSE ? CPU_ARM64_LSE : 0); }
RegisterSet RegisterSet_macroClobberedGPRs(void) { return (RegisterSet){ 1 << 11, 0 }; }
void B3JumpTable_generate(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data) { (void)jit, (void)params, (void)data; B3_unreachable("generator of a table"); }
void B3LowerMacros_truncateDoubleToInt32(MacroAssembler *jit, const B3StackmapGenerationParams *params, void *data) { (void)jit, (void)params, (void)data; B3_unreachable("truncate"); }

static void fillElements(void *to, const void *pattern, size_t size, size_t count)
{
    for (size_t i = 0; i < count; i++)
        memcpy((char *)to + i * size, pattern, size);
}
void operationMemoryMove(void *to, const void *from, size_t count) { memmove(to, from, count); }
void operationGCSafeMemoryMove(void *to, const void *from, size_t count) { memmove(to, from, count); }
void operationMemoryFill8(void *to, int32_t pattern, size_t count) { memset(to, pattern, count); }
void operationMemoryFill16(void *to, uint32_t pattern, size_t count) { fillElements(to, &pattern, 2, count); }
void operationMemoryFill32(void *to, uint32_t pattern, size_t count) { fillElements(to, &pattern, 4, count); }
void operationMemoryFill64(void *to, uint64_t pattern, size_t count) { fillElements(to, &pattern, 8, count); }
void operationGCSafeMemoryFill64(void *to, uint64_t pattern, size_t count) { fillElements(to, &pattern, 8, count); }
void operationMemoryFill128(void *to, uint64_t lane0, uint64_t lane1, size_t count) { fillElements(to, (uint64_t[]){ lane0, lane1 }, 16, count); }

const char *const loweringPhaseNames[] = {
    "reduceDoubleToFloat", "specializeSelect", "optimizeAssociativeExpressionTrees", "legalizeMemoryOffsets", "moveConstants", "canonicalizePrePostIncrements", "lowerMacros",
    "lowerMacrosAfterOptimizations",
};

static void fillTables(B3Procedure *p)
{
    Vector_for(&p->values, i) {
        const B3Value *v = p->values.data[i];
        if (!v || v->kind.opcode != B3_Patchpoint || ((const B3StackmapValue *)v)->generator != B3JumpTable_generate)
            continue;
        const B3JumpTable *t = ((const B3StackmapValue *)v)->generatorData;
        void *locations[4096];
        B3_check(t->numCases < 4096, "a table that the test cannot fill");
        for (uint32_t k = 0; k <= t->numCases; k++)
            locations[k] = (void *)(uintptr_t)(k + 1);
        B3JumpTable_fill(t, locations);
    }
}

bool runLoweringPhase(B3Procedure *p, LoweringPhase phase)
{
    switch (phase) {
    case Phase_reduceDoubleToFloat: B3_reduceDoubleToFloat(p); return true;
    case Phase_specializeSelect: return B3_specializeSelect(p);
    case Phase_optimizeAssociativeExpressionTrees: return B3_optimizeAssociativeExpressionTrees(p);
    case Phase_legalizeMemoryOffsets: B3_legalizeMemoryOffsets(p); return true;
    case Phase_moveConstants: B3_moveConstants(p); return true;
    case Phase_canonicalizePrePostIncrements: return B3_canonicalizePrePostIncrements(p);
    case Phase_lowerMacros: { bool changed = B3_lowerMacros(p); fillTables(p); return changed; }
    case Phase_lowerMacrosAfterOptimizations: return B3_lowerMacrosAfterOptimizations(p);
    case numLoweringPhases: break;
    }
    B3_unreachable("no such phase");
}

static bool isNumber(const B3Value *v) { return v->kind.opcode == B3_ArgumentReg || B3Value_isConstant(v); }

static const char *constantsAreOnce(const B3Procedure *p)
{
    const char *result = NULL;
    Arena scratch;
    Arena_begin(&scratch);
    uint32_t *uses = Arena_allocate(&scratch, (p->values.size + 1) * sizeof *uses), *stackmaps = Arena_allocate(&scratch, (p->values.size + 1) * sizeof *stackmaps);
    KeyMap seen = { .equal = B3ValueKey_equal };
    Vector_for(&p->values, u) {
        B3Value *user = p->values.data[u];
        for (uint32_t c = 0; user && c < B3Value_numChildren(user); c++) {
            uses[B3Value_children(user)[c]->index]++;
            stackmaps[B3Value_children(user)[c]->index] += B3Opcode_isStackmap(user->kind.opcode);
        }
    }
    Vector_for(&p->values, i) {
        const B3Value *v = p->values.data[i];
        if (!v || !isNumber(v))
            continue;
        if (v->kind.opcode == B3_ConstDouble) {
            if (uses[i] != stackmaps[i] && !AirArg_isValidFPImm64Form((int64_t)((const B3ConstValue *)v)->bits))
                result = "a double that belongs into the table";
            continue;
        }
        B3ValueKey *key = Arena_allocate(&scratch, sizeof *key);
        *key = B3Value_key(v);
        bool isNew;
        KeyMap_add(&scratch, &seen, B3ValueKey_hash(key), key, &isNew);
        if (!isNew)
            result = "a constant that stands twice";
    }
    Arena_end(&scratch);
    return result;
}

static bool isLeft(const B3Value *v, LoweringPhase phase)
{
    B3Opcode o = v->kind.opcode;
    bool isFP = B3Type_isFloat(v->type);
    if (phase == Phase_legalizeMemoryOffsets)
        return B3Opcode_isMemory(o) && !B3MemoryValue_isLegalOffset((const B3MemoryValue *)v, ((const B3MemoryValue *)v)->offset);
    if (phase == Phase_lowerMacros) {
        if (o == B3_Switch || (o == B3_Mod && isFP))
            return true;
        return B3_isX86 ? v->kind.isChill || o == B3_FMax || o == B3_FMin || o == B3_Depend : o == B3_Mod || o == B3_UMod;
    }
    if (phase == Phase_lowerMacrosAfterOptimizations) {
        if (o == B3_PurifyNaN || (o >= B3_MemoryMove && o <= B3_MemoryFill128) || ((o == B3_Ceil || o == B3_Floor || o == B3_FTrunc) && !B3_supportsFloatingPointRounding()))
            return true;
        return B3_isX86 ? o == B3_Abs || (o == B3_Neg && isFP) : o == B3_RotL;
    }
    return false;
}

const char *whatIsLeft(const B3Procedure *p, LoweringPhase phase)
{
    Vector_for(&p->values, i) {
        if (p->values.data[i] && isLeft(p->values.data[i], phase))
            return B3Opcode_name(p->values.data[i]->kind.opcode);
    }
    return phase == Phase_moveConstants ? constantsAreOnce(p) : NULL;
}

static uint64_t ofDouble(double d) { uint64_t x; memcpy(&x, &d, 8); return x; }
static double asDouble(uint64_t x) { double d; memcpy(&d, &x, 8); return d; }
static uint64_t ofFloat(float f) { uint32_t x; memcpy(&x, &f, 4); return x; }
static float asFloat(uint64_t x) { float f; memcpy(&f, &x, 4); return f; }

static bool knownCall(B3Run *run, const B3Value *v, const uint64_t *c, uint64_t *result)
{
    if (v->kind.opcode == B3_Patchpoint) {
        if (((const B3StackmapValue *)v)->generator != B3LowerMacros_truncateDoubleToInt32)
            return ((const B3StackmapValue *)v)->generator == B3JumpTable_generate;
        double d = asDouble(c[0]);
        *result = isnan(d) ? 0 : d >= 2147483647.0 ? INT32_MAX : d <= -2147483648.0 ? (uint32_t)INT32_MIN : (uint32_t)(int32_t)d;
        return true;
    }
    const void *f = (const void *)(uintptr_t)c[0];
#define IS(function) (f == (const void *)(function))
    if (IS((double (*)(double, double))fmod)) *result = ofDouble(fmod(asDouble(c[1]), asDouble(c[2])));
    else if (IS((double (*)(double))ceil)) *result = ofDouble(ceil(asDouble(c[1])));
    else if (IS((double (*)(double))floor)) *result = ofDouble(floor(asDouble(c[1])));
    else if (IS((double (*)(double))trunc)) *result = ofDouble(trunc(asDouble(c[1])));
    else if (IS(ceilf)) *result = ofFloat(ceilf(asFloat(c[1])));
    else if (IS(floorf)) *result = ofFloat(floorf(asFloat(c[1])));
    else if (IS(truncf)) *result = ofFloat(truncf(asFloat(c[1])));
    else {
        uint64_t at = c[1] - B3InterpreterBase, from = c[2] - B3InterpreterBase;
        uint32_t width = IS(operationMemoryFill16) ? 2 : IS(operationMemoryFill32) ? 4 : IS(operationMemoryFill64) || IS(operationGCSafeMemoryFill64) ? 8 : 1;
        bool isMove = IS(operationMemoryMove) || IS(operationGCSafeMemoryMove);
        if (!isMove && width == 1 && !IS(operationMemoryFill8))
            return false;
        B3_check(at <= run->size && c[3] <= (run->size - at) / width && (!isMove || (from <= run->size && c[3] <= run->size - from)), "a call writes outside of memory");
        if (isMove)
            memmove(run->memory + at, run->memory + from, c[3]);
        else
            fillElements(run->memory + at, &c[2], width, c[3]);
    }
#undef IS
    return true;
}

static const uint8_t *inDataSection(const B3Procedure *p, uint64_t address, uint32_t width)
{
    Vector_for(&p->dataSections, i) {
        uint64_t start = (uintptr_t)p->dataSections.data[i], size = B3DataSection_size(p->dataSections.data[i]);
        if (address >= start && address + width <= start + size)
            return (const uint8_t *)(uintptr_t)address;
    }
    return NULL;
}

static int32_t jumpOfTable(const B3Value *v, uint64_t target)
{
    const B3StackmapValue *s = (const B3StackmapValue *)v;
    if (s->generator != B3JumpTable_generate)
        return -1;
    B3_check(target && target <= ((const B3JumpTable *)s->generatorData)->numCases + 1, "a place of the table that nobody filled");
    return (int32_t)target - 1;
}

void prepareRun(B3Run *run)
{
    run->known = knownCall;
    run->outside = inDataSection;
    run->jump = jumpOfTable;
}

B3Value *newObserver(B3Procedure *p, uint32_t number, uint32_t count, B3Value *const *values)
{
    B3PatchpointValue *v = (B3PatchpointValue *)B3Procedure_add(p, B3Kind_make(B3_Patchpoint), B3_Void, NULL, 0, NULL);
    v->effects = (B3Effects){ .writesPinned = true };
    v->stackmap.generatorData = (void *)(uintptr_t)number;
    for (uint32_t i = 0; i < count; i++)
        B3StackmapValue_append(p, &v->stackmap, values[i], B3ValueRep_make(i % 3 == 2 ? B3ValueRep_SomeRegister : i % 3 ? B3ValueRep_WarmAny : B3ValueRep_ColdAny));
    return &v->stackmap.base;
}
