/// Each rule of B3_validate() is broken once on purpose, in a process of its own, and the validator has to name exactly that condition. The graph that is broken is valid itself.
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>
#include "../../../jsc/b3/B3Internal.h"

typedef struct Fixture {
    Arena arena;
    B3Procedure *p;
    B3BasicBlock *entry, *then, *otherwise, *end;
    B3Value *l, *i, *d, *f, *slot, *phi, *upsilon, *second, *branch, *check, *patch, *ret;
    AirStackSlot stackSlot;
} Fixture;

static B3Value *put(Fixture *x, B3BasicBlock *block, B3Opcode opcode, B3Type type, uint32_t count, B3Value *a, B3Value *b, B3Value *c)
{
    B3Value *v = B3Procedure_add(x->p, B3Kind_make(opcode), type, NULL, count, (B3Value *[]){ a, b, c });
    if (block->values.size && B3Value_effects(Vector_last(&block->values)).terminal)
        B3BasicBlock_appendNonTerminal(x->p, block, v);
    else
        B3BasicBlock_append(x->p, block, v);
    return v;
}

static B3Value *take(Fixture *x, B3BasicBlock *block, B3Value *v)
{
    B3BasicBlock_append(x->p, block, v);
    return v;
}

static B3FrequentedBlock to(B3BasicBlock *block) { return (B3FrequentedBlock){ block, FrequencyClass_Normal }; }

static void build(Fixture *x)
{
    Arena_begin(&x->arena);
    B3Procedure *p = x->p = B3Procedure_new(&x->arena);
    x->entry = B3Procedure_addBlock(p, 1);
    x->then = B3Procedure_addBlock(p, 1);
    x->otherwise = B3Procedure_addBlock(p, 1);
    x->end = B3Procedure_addBlock(p, 1);
    x->l = put(x, x->entry, B3_ArgumentReg, B3_Int64, 0, 0, 0, 0);
    ((B3ArgumentRegValue *)x->l)->reg = argumentGPR0;
    x->i = put(x, x->entry, B3_Trunc, B3_Int32, 1, x->l, 0, 0);
    x->d = take(x, x->entry, B3Procedure_addDoubleConstant(p, NULL, 1));
    x->f = take(x, x->entry, B3Procedure_addFloatConstant(p, NULL, 1));
    x->slot = put(x, x->entry, B3_SlotBase, B3_Int64, 0, 0, 0, 0);
    ((B3SlotBaseValue *)x->slot)->slot = &x->stackSlot;
    x->upsilon = put(x, x->entry, B3_Upsilon, B3_Void, 1, x->i, 0, 0);
    x->branch = put(x, x->entry, B3_Branch, B3_Void, 1, x->i, 0, 0);
    B3BasicBlock_setSuccessors(x->entry, to(x->then), to(x->otherwise));
    x->second = put(x, x->then, B3_Upsilon, B3_Void, 1, x->i, 0, 0);
    put(x, x->then, B3_Jump, B3_Void, 0, 0, 0, 0);
    B3BasicBlock_setSuccessor(x->then, to(x->end));
    put(x, x->otherwise, B3_Jump, B3_Void, 0, 0, 0, 0);
    B3BasicBlock_setSuccessor(x->otherwise, to(x->end));
    x->phi = put(x, x->end, B3_Phi, B3_Int32, 0, 0, 0, 0);
    ((B3UpsilonValue *)x->upsilon)->phi = x->phi;
    ((B3UpsilonValue *)x->second)->phi = x->phi;
    x->check = put(x, x->end, B3_Check, B3_Void, 1, x->phi, 0, 0);
    B3StackmapValue_append(p, (B3StackmapValue *)x->check, x->l, B3ValueRep_make(B3ValueRep_ColdAny));
    x->patch = put(x, x->end, B3_Patchpoint, B3_Int64, 0, 0, 0, 0);
    x->ret = put(x, x->end, B3_Return, B3_Void, 1, x->phi, 0, 0);
    B3Procedure_resetReachability(p);
}

typedef struct Text { char data[4096]; } Text;

static int run(Fixture *x, Text *said)
{
    int ends[2];
    fflush(NULL);
    if (pipe(ends))
        abort();
    pid_t child = fork();
    if (child < 0)
        abort();
    if (!child) {
        close(ends[0]);
        dup2(ends[1], 2);
        B3_validate(x->p, NULL);
        _exit(0);
    }
    close(ends[1]);
    size_t size = 0;
    char rest[4096];
    ssize_t got;
    for (;;) {
        got = read(ends[0], size < sizeof said->data - 1 ? said->data + size : rest, size < sizeof said->data - 1 ? sizeof said->data - 1 - size : sizeof rest);
        if (got < 0 && errno == EINTR)
            continue;
        if (got < 0)
            abort();
        if (!got)
            break;
        if (size < sizeof said->data - 1)
            size += (size_t)got;
    }
    said->data[size] = 0;
    close(ends[0]);
    int status;
    pid_t waited;
    do
        waited = waitpid(child, &status, 0);
    while (waited < 0 && errno == EINTR);
    if (waited != child)
        abort();
    return status;
}

static uint32_t tried, wrong;

static void expect(Fixture *x, const char *name, const char *condition)
{
    static Text said;
    tried++;
    int status = run(x, &said);
    bool isValid = WIFEXITED(status) && !WEXITSTATUS(status);
    bool rejected = WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT;
    char line[512];
    snprintf(line, sizeof line, "\n    %s (B3Validate.c:", condition ? condition : "");
    if (strstr(said.data, "Sanitizer") || strstr(said.data, "runtime error:") || (condition ? !rejected || !strstr(said.data, line) : !isValid)) {
        fprintf(stderr, "%s: wanted \"%s\", got \"%.*s\"\n", name, condition ? condition : "valid", (int)strcspn(said.data + (*said.data ? 26 : 0), "\n"), said.data + (*said.data ? 26 : 0));
        wrong++;
    }
}

#define BREAK(name, condition, ...) \
    do { \
        Fixture x = { 0 }; \
        build(&x); \
        __VA_ARGS__; \
        expect(&x, name, condition); \
        Arena_end(&x.arena); \
    } while (0)

static B3Value *ofLetter(Fixture *x, char letter)
{
    return letter == 'l' ? x->l : letter == 'i' ? x->i : letter == 'd' ? x->d : letter == 'f' ? x->f : letter == 's' ? x->slot : NULL;
}

/// A value of `opcode` with children i, l, d, f (types) or s (a slot), alone in a valid graph. No condition: it is valid.
static const struct { B3Opcode opcode; B3Type type; const char *children; const char *condition; uint8_t chill, traps; } values[] = {
    { B3_Nop, B3_Int32, "", "type == B3_Void", 0, 0 },
    { B3_Nop, B3_Void, "i", "!numChildren", 0, 0 },
    { B3_Nop, B3_Void, "", "!v->kind.isChill || v->kind.opcode == B3_Div || v->kind.opcode == B3_Mod", 1, 0 },
    { B3_Fence, B3_Void, "", NULL, 0, 0 },
    { B3_Identity, B3_Int32, "i", NULL, 0, 0 },
    { B3_Identity, B3_Int64, "i", "type == child[0]->type", 0, 0 },
    { B3_Identity, B3_Int32, "ii", "numChildren == 1", 0, 0 },
    { B3_Const32, B3_Int64, "", "v->kind.opcode != B3_Const32 || type == B3_Int32", 0, 0 },
    { B3_Const64, B3_Int32, "", "v->kind.opcode != B3_Const64 || type == B3_Int64", 0, 0 },
    { B3_ConstDouble, B3_Float, "", "v->kind.opcode != B3_ConstDouble || type == B3_Double", 0, 0 },
    { B3_ConstFloat, B3_Double, "", "v->kind.opcode != B3_ConstFloat || type == B3_Float", 0, 0 },
    { B3_Const128, B3_Double, "", "v->kind.opcode != B3_Const128 || type == B3_V128", 0, 0 },
    { B3_BottomTuple, B3_Int32, "", "B3Type_isTuple(type)", 0, 0 },
    { B3_FramePointer, B3_Int64, "", NULL, 0, 0 },
    { B3_FramePointer, B3_Int32, "", "type == B3_Int64", 0, 0 },
    { B3_Add, B3_Int32, "ii", NULL, 0, 0 },
    { B3_Add, B3_Int32, "ii", "!v->kind.traps || B3Opcode_isMemory(v->kind.opcode) || v->kind.opcode == B3_MemoryMove || (v->kind.opcode >= B3_MemoryFill8 && v->kind.opcode <= B3_MemoryFill128)", 0, 1 },
    { B3_Add, B3_Int32, "ii", "!v->kind.isChill || v->kind.opcode == B3_Div || v->kind.opcode == B3_Mod", 1, 0 },
    { B3_Div, B3_Int32, "ii", NULL, 1, 0 },
    { B3_Div, B3_Double, "dd", "!v->kind.isChill || B3Type_isInt(type)", 1, 0 },
    { B3_UDiv, B3_Int32, "ii", "!v->kind.isChill || v->kind.opcode == B3_Div || v->kind.opcode == B3_Mod", 1, 0 },
    { B3_Sub, B3_Int32, "li", "type == child[0]->type", 0, 0 },
    { B3_Sub, B3_Int32, "il", "type == child[1]->type", 0, 0 },
    { B3_BitAnd, B3_Int32, "i", "numChildren == 2", 0, 0 },
    { B3_FMax, B3_Double, "dd", NULL, 0, 0 },
    { B3_FMin, B3_Int32, "ii", "B3Type_isFloat(type)", 0, 0 },
    { B3_Neg, B3_Double, "f", "type == child[0]->type", 0, 0 },
    { B3_PurifyNaN, B3_Int64, "l", "B3Type_isFloat(type)", 0, 0 },
    { B3_Shl, B3_Int64, "li", NULL, 0, 0 },
    { B3_Shl, B3_Int64, "ll", "child[1]->type == B3_Int32", 0, 0 },
    { B3_RotR, B3_Double, "di", "B3Type_isInt(type)", 0, 0 },
    { B3_BitwiseCast, B3_Int64, "d", NULL, 0, 0 },
    { B3_BitwiseCast, B3_Int32, "d",
        "(type == B3_Int64 && child[0]->type == B3_Double) || (type == B3_Double && child[0]->type == B3_Int64) || (type == B3_Float && child[0]->type == B3_Int32) || (type == B3_Int32 && child[0]->type == B3_Float)", 0, 0 },
    { B3_SExt8, B3_Int32, "l", "child[0]->type == B3_Int32", 0, 0 },
    { B3_SExt16, B3_Int64, "i", "type == B3_Int32", 0, 0 },
    { B3_ZExt32, B3_Int64, "l", "child[0]->type == B3_Int32", 0, 0 },
    { B3_SExt32, B3_Int32, "i", "type == B3_Int64", 0, 0 },
    { B3_Clz, B3_Int32, "d", "B3Type_isInt(child[0]->type)", 0, 0 },
    { B3_Clz, B3_Double, "i", "B3Type_isInt(type)", 0, 0 },
    { B3_Trunc, B3_Float, "l", "(type == B3_Int32 && child[0]->type == B3_Int64) || (type == B3_Float && child[0]->type == B3_Double)", 0, 0 },
    { B3_Sqrt, B3_Double, "l", "B3Type_isFloat(child[0]->type)", 0, 0 },
    { B3_Abs, B3_Int64, "d", "B3Type_isFloat(type)", 0, 0 },
    { B3_IToD, B3_Double, "d", "B3Type_isInt(child[0]->type)", 0, 0 },
    { B3_IToD, B3_Float, "i", "type == B3_Double", 0, 0 },
    { B3_IToF, B3_Double, "i", "type == B3_Float", 0, 0 },
    { B3_FloatToDouble, B3_Double, "d", "child[0]->type == B3_Float", 0, 0 },
    { B3_FloatToDouble, B3_Float, "f", "type == B3_Double", 0, 0 },
    { B3_DoubleToFloat, B3_Float, "f", "child[0]->type == B3_Double", 0, 0 },
    { B3_DoubleToFloat, B3_Double, "d", "type == B3_Float", 0, 0 },
    { B3_Equal, B3_Int32, "dd", NULL, 0, 0 },
    { B3_LessThan, B3_Int32, "il", "child[0]->type == child[1]->type", 0, 0 },
    { B3_LessThan, B3_Int64, "ll", "type == B3_Int32", 0, 0 },
    { B3_Above, B3_Int32, "dd", "B3Type_isInt(child[0]->type)", 0, 0 },
    { B3_EqualOrUnordered, B3_Int32, "ii", "B3Type_isFloat(child[0]->type)", 0, 0 },
    { B3_Select, B3_Double, "idd", NULL, 0, 0 },
    { B3_Select, B3_Double, "ddd", "B3Type_isInt(child[0]->type)", 0, 0 },
    { B3_Select, B3_Double, "ifd", "type == child[1]->type", 0, 0 },
    { B3_Select, B3_Double, "idf", "type == child[2]->type", 0, 0 },
    { B3_Load, B3_Double, "l", NULL, 0, 1 },
    { B3_Load, B3_Void, "l", "v->kind.opcode == B3_Load ? isNumeric(type) : type == B3_Int32", 0, 0 },
    { B3_Load8Z, B3_Int64, "l", "v->kind.opcode == B3_Load ? isNumeric(type) : type == B3_Int32", 0, 0 },
    { B3_Load, B3_Int64, "i", "child[0]->type == B3_Int64", 0, 0 },
    { B3_Load, B3_Int64, "l", "!v->kind.isChill || v->kind.opcode == B3_Div || v->kind.opcode == B3_Mod", 1, 0 },
    { B3_Store, B3_Void, "dl", NULL, 0, 0 },
    { B3_Store, B3_Int32, "dl", "type == B3_Void", 0, 0 },
    { B3_Store, B3_Void, "di", "child[1]->type == B3_Int64", 0, 0 },
    { B3_Store8, B3_Void, "ll", "v->kind.opcode == B3_Store || child[0]->type == B3_Int32", 0, 0 },
    { B3_Store, B3_Void, "l", "numChildren == 2", 0, 0 },
    { B3_MemoryMove, B3_Void, "lll", NULL, 0, 0 },
    { B3_MemoryMove, B3_Void, "lli", "child[2]->type == B3_Int64", 0, 0 },
    { B3_MemoryFill8, B3_Void, "lll", "child[1]->type == (v->kind.opcode == B3_MemoryMove || v->kind.opcode == B3_MemoryFill64 ? B3_Int64 : v->kind.opcode == B3_MemoryFill128 ? B3_V128 : B3_Int32)", 0, 0 },
    { B3_AtomicWeakCAS, B3_Int32, "lll", NULL, 0, 0 },
    { B3_AtomicWeakCAS, B3_Int64, "lll", "type == B3_Int32", 0, 0 },
    { B3_AtomicWeakCAS, B3_Int32, "lil", "child[0]->type == child[1]->type", 0, 0 },
    { B3_AtomicStrongCAS, B3_Int64, "lll", NULL, 0, 0 },
    { B3_AtomicStrongCAS, B3_Int32, "lll", "type == child[0]->type", 0, 0 },
    { B3_AtomicStrongCAS, B3_Int64, "lil", "type == child[1]->type", 0, 0 },
    { B3_AtomicXchgAdd, B3_Int32, "il", NULL, 0, 0 },
    { B3_AtomicXchg, B3_Double, "dl", "B3Type_isInt(type)", 0, 0 },
    { B3_AtomicXchg, B3_Int32, "ii", "child[1]->type == B3_Int64", 0, 0 },
    { B3_Depend, B3_Double, "d", "B3Type_isInt(type)", 0, 0 },
    { B3_CCall, B3_Double, "ldd", NULL, 0, 0 },
    { B3_CCall, B3_Double, "id", "child[0]->type == B3_Int64", 0, 0 },
    { B3_CCall, B3_Double, "", "numChildren >= 1", 0, 0 },
    { B3_CheckAdd, B3_Int32, "il", "type == child[0]->type && type == child[1]->type", 0, 0 },
    { B3_CheckSub, B3_Int64, "ii", "type == child[0]->type && type == child[1]->type", 0, 0 },
    { B3_VectorNot, B3_V128, "i", "child[0]->type == first", 0, 0 },
    { B3_CheckAdd, B3_Int32, "ii", NULL, 0, 0 },
    { B3_CheckAdd, B3_Int32, "i", "numChildren >= 2", 0, 0 },
    { B3_CheckMul, B3_Double, "dd", "B3Type_isInt(child[0]->type)", 0, 0 },
    { B3_CheckMul, B3_Int32, "id", "B3Type_isInt(child[1]->type)", 0, 0 },
    { B3_Check, B3_Void, "d", "B3Type_isInt(child[0]->type)", 0, 0 },
    { B3_Extract, B3_Int64, "l", "B3Type_isTuple(child[0]->type)", 0, 0 },
    { B3_Phi, B3_Void, "", "type != B3_Void", 0, 0 },
    { B3_WasmAddress, B3_Int64, "l", NULL, 0, 0 },
};

int main(void)
{
    for (size_t n = 0; n < sizeof values / sizeof *values; n++) {
        Fixture x = { 0 };
        build(&x);
        char name[128];
        uint32_t count = 0;
        B3Value *children[3] = { 0 };
        for (const char *c = values[n].children; *c && count < 3; c++) {
            children[count] = ofLetter(&x, *c);
            if (!children[count])
                children[count] = x.i;
            count++;
        }
        B3Value *v = put(&x, x.end, values[n].opcode, values[n].type, count, children[0], children[1], children[2]);
        v->kind.isChill = values[n].chill;
        v->kind.traps = values[n].traps;
        snprintf(name, sizeof name, "%zu %s(%s)", n, B3Opcode_name(values[n].opcode), values[n].children);
        expect(&x, name, values[n].condition);
        Arena_end(&x.arena);
    }

    BREAK("the graph itself", NULL, (void)0);
    BREAK("empty tuple", "p->tuples.data[tuple].count", B3Procedure_addTuple(x.p, (B3Type[]){ B3_Void }, 0));
    BREAK("Void in a tuple", "isNumeric(p->tuples.data[tuple].types[i])", B3Procedure_addTuple(x.p, (B3Type[]){ B3_Int64, B3_Void }, 2));
    BREAK("value in no block", "val->owner[i]", B3Procedure_addInt32Constant(x.p, NULL, 1));
    BREAK("value of nobody", "isInProcedure(val, v)", x.p->values.data[x.patch->index] = NULL);
    BREAK("value twice", "!val->owner[v->index]", B3BasicBlock_appendNonTerminal(x.p, x.end, x.patch));
    BREAK("empty block", "block->values.size >= 1", x.then->values.size = 0);
    BREAK("terminal in the middle", "!effects.terminal", B3BasicBlock_append(x.p, x.then, B3Procedure_add(x.p, B3Kind_make(B3_Oops), B3_Void, NULL, 0, NULL)));
    BREAK("no terminal", "effects.terminal", B3Value_replaceWithNop(Vector_last(&x.then->values)));
    BREAK("use in front of the birth", "val->place[i] > val->place[child->index]", x.i->child[0] = x.slot);
    BREAK("use that is not dominated", "Dominators_dominates(val->dominators, val->owner[child->index]->index, val->owner[i]->index)", x.ret->child[0] = put(&x, x.then, B3_Neg, B3_Int32, 1, x.i, 0, 0));
    BREAK("no child", "child", x.ret->child[0] = NULL);
    BREAK("child of nobody", "isInProcedure(val, child)",
        B3Value *gone = put(&x, x.entry, B3_Neg, B3_Int32, 1, x.i, 0, 0); x.ret->child[0] = gone; x.entry->values.data[x.entry->values.size - 2] = x.branch; x.entry->values.size--; B3Procedure_deleteValue(x.p, gone));
    BREAK("Void as a child", "child[i]->type != B3_Void", x.ret->child[0] = x.check);
    BREAK("edge that is not known", "isKnown", x.end->predecessors.size = 1);
    BREAK("edge that is not there", "isEdge", B3BasicBlock_addPredecessor(x.end, x.entry));
    BREAK("predecessor twice", "!BitVector_get(&seen, predecessor->index)", Vector_append(&x.arena, &x.end->predecessors, x.then));
    BREAK("Upsilon without a phi", "phi", ((B3UpsilonValue *)x.second)->phi = NULL);
    BREAK("Upsilon to something else", "phi->kind.opcode == B3_Phi", ((B3UpsilonValue *)x.second)->phi = x.i);
    BREAK("Upsilon of another type", "child[0]->type == phi->type", x.second->child[0] = x.l);
    BREAK("way without an Upsilon", "!isAnyPhiUndominatedAtTheEntry", B3Value_replaceWithNop(x.upsilon));
    BREAK("Upsilon that is not needed", NULL, B3Value_replaceWithNop(x.second));
    BREAK("Branch with one way", "numSuccessors == 2", x.entry->successors.size = 1; x.otherwise->predecessors.size = 0);
    BREAK("Return with a way on", "!numSuccessors", B3BasicBlock_setSuccessor(x.end, to(x.end)); B3BasicBlock_addPredecessor(x.end, x.end));
    BREAK("Branch on a double", "B3Type_isInt(child[0]->type)", x.branch->child[0] = x.d);
    BREAK("Jump with two ways", "numSuccessors == 1", x.then->successors.size = 0; B3BasicBlock_setSuccessors(x.then, to(x.end), to(x.end)));
    BREAK("reps behind the children", "v->list.size >= stackmap->reps.size",
        for (int n = 0; n < 3; n++) Vector_append(&x.arena, &((B3StackmapValue *)x.check)->reps, B3ValueRep_make(B3ValueRep_WarmAny)));
    BREAK("condition of a Check elsewhere", "B3StackmapValue_rep((const B3StackmapValue *)v, 0).kind == B3ValueRep_WarmAny", ((B3StackmapValue *)x.check)->reps.data[0].kind = B3ValueRep_SomeRegister);
    BREAK("clobber in a Check", "v->kind.opcode == B3_Patchpoint", B3StackmapValue_append(x.p, (B3StackmapValue *)x.check, x.l, B3ValueRep_make(B3ValueRep_SomeRegisterWithClobber)));
    BREAK("clobber in a Patchpoint", NULL, B3StackmapValue_append(x.p, (B3StackmapValue *)x.patch, x.l, B3ValueRep_make(B3ValueRep_SomeRegisterWithClobber)));
    BREAK("early register as a use", "role == ConstraintRole_Def", B3StackmapValue_append(x.p, (B3StackmapValue *)x.patch, x.l, B3ValueRep_make(B3ValueRep_SomeEarlyRegister)));
    BREAK("cold result", "role == ConstraintRole_Use", ((B3PatchpointValue *)x.patch)->resultConstraints.data[0].kind = B3ValueRep_ColdAny);
    BREAK("double in a general register", "B3Type_isInt(type)", B3StackmapValue_append(x.p, (B3StackmapValue *)x.patch, x.d, B3ValueRep_reg(argumentGPR0)));
    BREAK("whole number in a register for doubles", "B3Type_isFloat(type) || type == B3_V128", B3StackmapValue_append(x.p, (B3StackmapValue *)x.patch, x.l, B3ValueRep_reg(firstFPRIndex)));
    BREAK("constant wanted", "!\"a place that only the result of the compiler may name\"", B3StackmapValue_append(x.p, (B3StackmapValue *)x.patch, x.l, B3ValueRep_make(B3ValueRep_Constant)));
    BREAK("two results for one", "patch->resultConstraints.size == 1", Vector_append(&x.arena, &((B3PatchpointValue *)x.patch)->resultConstraints, B3ValueRep_make(B3ValueRep_SomeRegister)));
    BREAK("tuple of two", NULL, x.patch->type = B3Procedure_addTuple(x.p, (B3Type[]){ B3_Int64, B3_Double }, 2);
        Vector_append(&x.arena, &((B3PatchpointValue *)x.patch)->resultConstraints, B3ValueRep_make(B3ValueRep_SomeRegister)));
    BREAK("tuple with one result", "patch->resultConstraints.size == val->p->tuples.data[tuple].count", x.patch->type = B3Procedure_addTuple(x.p, (B3Type[]){ B3_Int64, B3_Double }, 2));
    BREAK("tuple index", "index >= 0 && (uint32_t)index < val->p->tuples.data[tuple].count",
        x.patch->type = B3Procedure_addTuple(x.p, (B3Type[]){ B3_Int64, B3_Double }, 2);
        Vector_append(&x.arena, &((B3PatchpointValue *)x.patch)->resultConstraints, B3ValueRep_make(B3ValueRep_SomeRegister));
        ((B3ExtractValue *)put(&x, x.end, B3_Extract, B3_Int64, 1, x.patch, 0, 0))->index = -1);
    BREAK("tuple type", "type == val->p->tuples.data[tuple].types[index]",
        x.patch->type = B3Procedure_addTuple(x.p, (B3Type[]){ B3_Int64, B3_Double }, 2);
        Vector_append(&x.arena, &((B3PatchpointValue *)x.patch)->resultConstraints, B3ValueRep_make(B3ValueRep_SomeRegister));
        put(&x, x.end, B3_Extract, B3_Double, 1, x.patch, 0, 0));
    BREAK("invalid constraint", "B3Reg_name(rep.reg)", B3StackmapValue_append(x.p, (B3StackmapValue *)x.patch, x.d, B3ValueRep_reg(InvalidReg)));
    BREAK("narrow end", NULL, x.stackSlot.byteSize = 8;
        ((B3MemoryValue *)put(&x, x.end, B3_Load8Z, B3_Int32, 1, x.slot, 0, 0))->offset = 7);
    BREAK("unbound slot", "((const B3SlotBaseValue *)v)->slot", ((B3SlotBaseValue *)x.slot)->slot = NULL);
    BREAK("unbound get", "((const B3VariableValue *)v)->variable", put(&x, x.end, B3_Get, B3_Int64, 0, 0, 0, 0));
    BREAK("unbound set", "((const B3VariableValue *)v)->variable", put(&x, x.end, B3_Set, B3_Void, 1, x.i, 0, 0));
    BREAK("typed set", "type == B3_Void", put(&x, x.end, B3_Set, B3_Int64, 1, x.i, 0, 0));
    BREAK("typed upsilon", "type == B3_Void", x.upsilon->type = B3_Int32);
    BREAK("typed check", "type == B3_Void", x.check->type = B3_Int32);
    BREAK("bad scalar", "v->kind.opcode != B3_ConstDouble || type == B3_Double", x.d->type = 99);
    BREAK("bad tuple", "(type & ~B3_Tuple) < val->p->tuples.size", put(&x, x.end, B3_BottomTuple, B3_Tuple | 9, 0, 0, 0, 0));
    BREAK("slot end", "(uint64_t)memory->offset + (1u << width) <= slot->byteSize", x.stackSlot.byteSize = 8;
        ((B3MemoryValue *)put(&x, x.end, B3_Load, B3_Int64, 1, x.slot, 0, 0))->offset = 1);
    BREAK("invalid register", "B3Reg_name(((const B3ArgumentRegValue *)v)->reg)", ((B3ArgumentRegValue *)x.l)->reg = InvalidReg);
    BREAK("forbidden clone", "!v->kind.isCloningForbidden || v->kind.opcode == B3_Patchpoint", x.l->kind.isCloningForbidden = true);
    BREAK("slot in front", "((const B3MemoryValue *)v)->offset >= 0", ((B3MemoryValue *)put(&x, x.end, B3_Load, B3_Int64, 1, x.slot, 0, 0))->offset = -8);
    BREAK("fence of a double", "B3Type_isInt(accessType(v))", ((B3MemoryValue *)put(&x, x.end, B3_Load, B3_Double, 1, x.l, 0, 0))->fenceRange = B3_HEAP_TOP);
    BREAK("width of an atomic", "(((const B3MemoryValue *)v)->accessWidth == Width64 ? B3_Int64 : B3_Int32) == accessType(v)",
        ((B3MemoryValue *)put(&x, x.end, B3_AtomicXchg, B3_Int32, 2, x.i, x.l, 0))->accessWidth = Width64);
    BREAK("fill that is safe for the collector", "!((const B3BulkMemoryValue *)v)->isGCSafe || v->kind.opcode == B3_MemoryMove || v->kind.opcode == B3_MemoryFill64",
        ((B3BulkMemoryValue *)put(&x, x.end, B3_MemoryFill8, B3_Void, 3, x.l, x.i, x.l))->isGCSafe = true);
    BREAK("exit that reads nothing", "!effects.exitsSideways || effects.reads.begin != effects.reads.end", ((B3PatchpointValue *)x.patch)->effects = (B3Effects){ .exitsSideways = true });
    BREAK("variable of nothing", "p->variables.data[i]->type != B3_Void", B3Procedure_addVariable(x.p, B3_Void));
    BREAK("variable of another type", "child[0]->type == ((const B3VariableValue *)v)->variable->type",
        ((B3VariableValue *)put(&x, x.end, B3_Set, B3_Void, 1, x.i, 0, 0))->variable = B3Procedure_addVariable(x.p, B3_Int64));
    for (int isTwice = 0; isTwice < 2; isTwice++)
        BREAK("Switch", isTwice ? "sorted[i - 1] != sorted[i]" : NULL,
            B3Value *old = Vector_last(&x.entry->values); x.entry->values.size--; B3Procedure_deleteValue(x.p, old); x.entry->successors.size = 0;
            B3SwitchValue *s = (B3SwitchValue *)put(&x, x.entry, B3_Switch, B3_Void, 1, x.i, 0, 0);
            B3SwitchValue_setFallThrough(s, x.entry, to(x.otherwise)); B3SwitchValue_appendCase(s, x.entry, 7, to(x.then)); B3SwitchValue_appendCase(s, x.entry, isTwice ? 7 : -7, to(x.end));
            B3Procedure_resetReachability(x.p));
    BREAK("Switch without a case for a way", "val->owner[v->index]->successors.size == count + 1",
        B3Value *old = Vector_last(&x.entry->values); x.entry->values.size--; B3Procedure_deleteValue(x.p, old); put(&x, x.entry, B3_Switch, B3_Void, 1, x.i, 0, 0));
    BREAK("EntrySwitch", "numSuccessors == val->p->numEntrypoints",
        B3Value *old = Vector_last(&x.entry->values); x.entry->values.size--; B3Procedure_deleteValue(x.p, old); put(&x, x.entry, B3_EntrySwitch, B3_Void, 0, 0, 0, 0));

    printf("%u graphs, %u wrong\n", tried, wrong);
    return wrong != 0;
}
