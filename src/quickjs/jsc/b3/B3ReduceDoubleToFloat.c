/// JavaScriptCore: b3/B3ReduceDoubleToFloat.cpp (BSD, two clauses). Arithmetic on doubles whose result becomes a float is done on floats where that gives the same. Written anew in C.
#include "B3Lowering.h"
#include <math.h>

typedef struct DoubleToFloatReduction {
    B3Procedure *proc;
    Arena scratch;
    B3InsertionSet insertionSet;
    /// Doubles that somebody needs as a double.
    BitVector valuesUsedAsDouble;
    /// Phis of type Double that hold more than a float can.
    BitVector phisContainingDouble;
    /// Values that gave a Double and give a Float now, without Phis.
    BitVector convertedValue;
    BitVector convertedPhis;
    bool insertedIdentity;
} DoubleToFloatReduction;

static bool contains(const BitVector *set, const B3Value *v) { return BitVector_get(set, v->index); }
/// True if it was not in there.
static bool add(DoubleToFloatReduction *r, BitVector *set, const B3Value *v) { return !BitVector_set(&r->scratch, set, v->index); }
static B3Value *phiOf(const B3Value *upsilon) { return ((const B3UpsilonValue *)upsilon)->phi; }

static void replaceWithIdentity(DoubleToFloatReduction *r, B3Value *v, B3Value *with)
{
    B3Value_replaceWithIdentity(v, with);
    r->insertedIdentity = true;
}

/// The double goes to a float and back without a change of a bit.
static bool isExactlyAFloat(const B3Value *constant)
{
    double value = B3Value_asDouble(constant), back = (double)(float)value;
    return !memcmp(&value, &back, sizeof value);
}

static bool canBypassWidening(const B3Value *v)
{
    if (v->kind.opcode != B3_FloatToDouble)
        return false;
    const B3Value *input = v->child[0];
    switch (input->kind.opcode) {
    case B3_ConstFloat:
        return !isnan(B3Value_asFloat(input));
    case B3_IToF: case B3_DoubleToFloat: case B3_PurifyNaN:
        return true;
    default:
        return false;
    }
}

static bool findCandidates(DoubleToFloatReduction *r)
{
    bool found = false;
    Vector(B3Value *) upsilons = { 0 };
    Vector_for(&r->proc->blocks, b) {
        const B3BasicBlock *block = r->proc->blocks.data[b];
        if (!block)
            continue;
        Vector_for(&block->values, i) {
            B3Value *v = block->values.data[i];
            B3Value_performSubstitution(v);
            if (v->kind.opcode == B3_DoubleToFloat) {
                found = true;
                if (canBypassWidening(v->child[0]))
                    replaceWithIdentity(r, v, v->child[0]->child[0]);
                continue;
            }
            if (v->kind.opcode == B3_FloatToDouble)
                found = true;
            if (v->kind.opcode == B3_Upsilon) {
                if (v->child[0]->type == B3_Double)
                    Vector_append(&r->scratch, &upsilons, v);
                continue;
            }
            B3Value **children = B3Value_children(v);
            for (uint32_t c = 0; c < B3Value_numChildren(v); c++) {
                if (children[c]->type == B3_Double)
                    add(r, &r->valuesUsedAsDouble, children[c]);
            }
        }
    }
    if (!found)
        return false;
    bool changedPhiState;
    do {
        changedPhiState = false;
        Vector_for(&upsilons, i) {
            const B3Value *child = upsilons.data[i]->child[0];
            if (contains(&r->valuesUsedAsDouble, phiOf(upsilons.data[i])) && add(r, &r->valuesUsedAsDouble, child) && child->kind.opcode == B3_Phi)
                changedPhiState = true;
        }
    } while (changedPhiState);
    return true;
}

static void findPhisContainingFloat(DoubleToFloatReduction *r)
{
    Vector(B3Value *) upsilons = { 0 };
    Vector_for(&r->proc->blocks, b) {
        const B3BasicBlock *block = r->proc->blocks.data[b];
        if (!block)
            continue;
        Vector_for(&block->values, i) {
            B3Value *v = block->values.data[i];
            if (v->kind.opcode != B3_Upsilon)
                continue;
            const B3Value *child = v->child[0];
            if (child->type != B3_Double || child->kind.opcode == B3_FloatToDouble || (B3Value_hasDouble(child) && isExactlyAFloat(child)))
                continue;
            if (child->kind.opcode == B3_Phi)
                Vector_append(&r->scratch, &upsilons, v);
            else
                add(r, &r->phisContainingDouble, phiOf(v));
        }
    }
    bool changedPhiState;
    do {
        changedPhiState = false;
        Vector_for(&upsilons, i) {
            if (contains(&r->phisContainingDouble, upsilons.data[i]->child[0]))
                changedPhiState |= add(r, &r->phisContainingDouble, phiOf(upsilons.data[i]));
        }
    } while (changedPhiState);
}

static bool canBeTransformedToFloat(const DoubleToFloatReduction *r, const B3Value *v)
{
    if (v->kind.opcode == B3_FloatToDouble)
        return true;
    if (B3Value_hasDouble(v))
        return isExactlyAFloat(v);
    if (v->kind.opcode == B3_Phi)
        return v->type == B3_Float || (v->type == B3_Double && !contains(&r->phisContainingDouble, v));
    return false;
}

static void convertPhi(DoubleToFloatReduction *r, B3Value *phi)
{
    B3_check(phi->kind.opcode == B3_Phi && phi->type == B3_Double, "convertPhi");
    phi->type = B3_Float;
    add(r, &r->convertedPhis, phi);
}

static B3Value *insertFloatConstant(DoubleToFloatReduction *r, uint32_t index, const B3Value *constant)
{
    return B3InsertionSet_insertValue(&r->insertionSet, index, B3Procedure_addFloatConstant(r->proc, constant->origin, (float)B3Value_asDouble(constant)));
}

static B3Value *transformToFloat(DoubleToFloatReduction *r, B3Value *v, uint32_t index)
{
    if (v->kind.opcode == B3_FloatToDouble)
        return v->child[0];
    if (B3Value_hasDouble(v))
        return insertFloatConstant(r, index, v);
    B3_check(v->kind.opcode == B3_Phi, "transformToFloat");
    if (v->type == B3_Double)
        convertPhi(r, v);
    return v;
}

static bool attemptTwoOperandsSimplify(DoubleToFloatReduction *r, B3Value *candidate, uint32_t index)
{
    B3Value *left = candidate->child[0], *right = candidate->child[1];
    if (!canBeTransformedToFloat(r, left) || !canBeTransformedToFloat(r, right) || (B3Value_hasDouble(left) && B3Value_hasDouble(right)))
        return false;
    add(r, &r->convertedValue, candidate);
    candidate->child[0] = transformToFloat(r, left, index);
    candidate->child[1] = transformToFloat(r, right, index);
    return true;
}

/// A double holds every whole number of 32 bits, one of 64 bits it rounds before the float does (WebKit takes every IToD).
static bool isExactInDouble(const B3Value *integer) { return integer->type == B3_Int32 || integer->kind.opcode == B3_ZExt32 || integer->kind.opcode == B3_SExt32; }

static void simplifyValue(DoubleToFloatReduction *r, B3Value *v, uint32_t index)
{
    switch ((B3Opcode)v->kind.opcode) {
    case B3_Add: case B3_Sub: case B3_Mul: case B3_Div:
        if (attemptTwoOperandsSimplify(r, v, index))
            v->type = B3_Float;
        return;
    case B3_PurifyNaN: case B3_Abs: case B3_Ceil: case B3_Floor: case B3_FTrunc: case B3_Neg: case B3_Sqrt:
        if ((v->kind.opcode == B3_Abs || v->kind.opcode == B3_Neg) && v->child[0]->kind.opcode == B3_FloatToDouble && !canBypassWidening(v->child[0]))
            return;
        if (canBeTransformedToFloat(r, v->child[0])) {
            v->child[0] = transformToFloat(r, v->child[0], index);
            v->type = B3_Float;
            add(r, &r->convertedValue, v);
        }
        return;
    case B3_IToD: {
        if (!isExactInDouble(v->child[0]))
            return;
        B3Value *iToF = B3InsertionSet_insertNew(&r->insertionSet, index, B3Kind_make(B3_IToF), v->origin, v->child[0], NULL, NULL);
        v->type = B3_Float;
        replaceWithIdentity(r, v, iToF);
        add(r, &r->convertedValue, v);
        return;
    }
    case B3_FloatToDouble:
        if (!canBypassWidening(v))
            return;
        v->type = B3_Float;
        replaceWithIdentity(r, v, v->child[0]);
        add(r, &r->convertedValue, v);
        return;
    case B3_Phi:
        if (v->type == B3_Double)
            convertPhi(r, v);
        return;
    B3_CASES_CONSTANT:
    B3_CASES_LOAD:
    B3_CASES_STORE:
    B3_CASES_ATOMIC:
    B3_CASES_MEMORY_FILL:
    B3_CASES_COMPARE:
    B3_CASES_CHECK_MATH:
    B3_CASES_TERMINAL:
    B3_CASES_VECTOR:
    case B3_Mod: case B3_UDiv: case B3_UMod: case B3_MulHigh: case B3_UMulHigh: case B3_FMax: case B3_FMin: case B3_BitAnd: case B3_BitOr: case B3_BitXor: case B3_Shl: case B3_SShr:
    case B3_ZShr: case B3_RotR: case B3_RotL: case B3_Identity: case B3_Opaque: case B3_Clz: case B3_Depend: case B3_BitwiseCast: case B3_SExt8: case B3_SExt16: case B3_SExt8To64:
    case B3_SExt16To64: case B3_SExt32: case B3_ZExt32: case B3_Trunc: case B3_IToF: case B3_DoubleToFloat: case B3_Nop: case B3_BottomTuple: case B3_Set: case B3_Get: case B3_SlotBase:
    case B3_ArgumentReg: case B3_FramePointer: case B3_Select: case B3_WasmAddress: case B3_MemoryMove: case B3_Fence: case B3_CCall: case B3_Patchpoint: case B3_Extract: case B3_Check:
    case B3_WasmBoundsCheck: case B3_Upsilon:
        return;
    case B3_NumOpcodes:
        break;
    }
    B3_unreachable("reduceDoubleToFloat");
}

static bool isComparisonThatFloatsHave(B3Opcode o)
{
    return o == B3_Equal || o == B3_NotEqual || o == B3_LessThan || o == B3_GreaterThan || o == B3_LessEqual || o == B3_GreaterEqual || o == B3_EqualOrUnordered;
}

static void simplify(DoubleToFloatReduction *r)
{
    Vector(B3Value *) upsilonReferencingDoublePhi = { 0 };
    Vector_for(&r->proc->blocks, b) {
        B3BasicBlock *block = r->proc->blocks.data[b];
        if (!block)
            continue;
        Vector_for(&block->values, i) {
            B3Value *v = block->values.data[i];
            if (isComparisonThatFloatsHave(v->kind.opcode)) {
                attemptTwoOperandsSimplify(r, v, i);
                continue;
            }
            if (v->kind.opcode == B3_Upsilon) {
                if (v->child[0]->kind.opcode == B3_Phi && v->child[0]->type == B3_Double)
                    Vector_append(&r->scratch, &upsilonReferencingDoublePhi, v);
                continue;
            }
            if (!contains(&r->valuesUsedAsDouble, v))
                simplifyValue(r, v, i);
        }
        B3InsertionSet_execute(&r->insertionSet, block);
    }
    bool changedPhi;
    do {
        changedPhi = false;
        Vector_for(&upsilonReferencingDoublePhi, i) {
            B3Value *v = upsilonReferencingDoublePhi.data[i], *child = v->child[0];
            if (phiOf(v)->type == B3_Float && child->type == B3_Double && !contains(&r->phisContainingDouble, child)) {
                convertPhi(r, child);
                changedPhi = true;
            }
        }
    } while (changedPhi);
}

/// Behind simplify() a DoubleToFloat may stand over a float and an Upsilon may give a Double to a Phi of floats.
static void cleanUp(DoubleToFloatReduction *r)
{
    Vector_for(&r->proc->blocks, b) {
        B3BasicBlock *block = r->proc->blocks.data[b];
        if (!block)
            continue;
        Vector_for(&block->values, i) {
            B3Value *v = block->values.data[i];
            if (v->kind.opcode == B3_DoubleToFloat && v->child[0]->type == B3_Float) {
                replaceWithIdentity(r, v, v->child[0]);
                continue;
            }
            if (v->kind.opcode == B3_Upsilon && phiOf(v)->type == B3_Float) {
                B3Value *child = v->child[0];
                if (child->type != B3_Double)
                    continue;
                if (canBypassWidening(child))
                    v->child[0] = child->child[0];
                else if (B3Value_hasDouble(child))
                    v->child[0] = insertFloatConstant(r, i, child);
                else
                    v->child[0] = B3InsertionSet_insertNew(&r->insertionSet, i, B3Kind_make(B3_DoubleToFloat), v->origin, child, NULL, NULL);
                continue;
            }
            if (contains(&r->convertedValue, v))
                continue;
            B3Value **children = B3Value_children(v);
            for (uint32_t c = 0; c < B3Value_numChildren(v); c++) {
                if (contains(&r->convertedPhis, children[c]))
                    children[c] = B3InsertionSet_insertNew(&r->insertionSet, i, B3Kind_make(B3_FloatToDouble), v->origin, children[c], NULL, NULL);
            }
        }
        B3InsertionSet_execute(&r->insertionSet, block);
    }
}

void B3_reduceDoubleToFloat(B3Procedure *p)
{
    B3PhaseScope_begin(p, "reduceDoubleToFloat");
    DoubleToFloatReduction r = { .proc = p };
    Arena_begin(&r.scratch);
    B3InsertionSet_init(&r.insertionSet, p);
    if (findCandidates(&r)) {
        findPhisContainingFloat(&r);
        simplify(&r);
        cleanUp(&r);
        if (r.insertedIdentity) {
            Vector_for(&p->values, i) {
                if (p->values.data[i])
                    B3Value_performSubstitution(p->values.data[i]);
            }
        }
    }
    Arena_end(&r.scratch);
    B3PhaseScope_end(p);
}
