/// JavaScriptCore: b3/air/AirGenerate.cpp, AirCodeGenerator.h, AirGenerated.cpp (BSD, two clauses). Written anew in C.
///
/// The order of the phases, and the two ways to write the code: a chain of tail calls with a function for each kind of opcode, and a walk over the blocks that also tells the disassembler where each
/// instruction lies. There the chain has a function for each opcode; here the table of MacroAssemblerEmit.c has them, and what is left are eight.
#include "AirInternal.h"
#include "AirAllocateRegistersAndStackAndGenerateCode.h"
#include "AirDisassembler.h"
#include "options.h"

static void lowerAndOrderForLevel0(AirCode *c)
{
    Air_lowerAfterRegAlloc(c);
    Air_lowerEntrySwitch(c);
    Air_optimizeBlockOrder(c);
}

static void optimizeAndAllocate(AirCode *c)
{
    Air_simplifyCFG(c);
    Air_eliminateDeadCode(c);
    Air_allocateRegistersByGreedy(c);
    Air_lowerAfterRegAlloc(c);
    Air_fixObviousSpills(c);
    Air_allocateStackByGraphColoring(c);
    Air_lowerStackArgs(c);
    Air_simplifyCFG(c);
    bool cfgMayHaveChanged = false;
    if (c->proc->needsUsedRegisters)
        cfgMayHaveChanged |= Air_reportUsedRegisters(c);
    Air_fixPartialRegisterStalls(c);
    cfgMayHaveChanged |= Air_lowerEntrySwitch(c);
    if (cfgMayHaveChanged)
        Air_simplifyCFG(c);
#if !defined(__x86_64__) && !defined(_M_X64)
    if (Options.useAirOptimizePairedLoadStore)
        Air_optimizePairedLoadStore(c);
#endif
    Air_optimizeBlockOrder(c);
}

void Air_prepareForGeneration(AirCode *c)
{
    AirCode_resetReachability(c);
#ifdef LOKMA_JIT_TESTS
    Air_validate(c, NULL);
#endif
    if (c->optLevel)
        optimizeAndAllocate(c);
    else
        lowerAndOrderForLevel0(c);
#ifdef LOKMA_JIT_TESTS
    Air_validate(c, NULL);
#endif
    if (!c->optLevel) {
        c->generateAndAllocateRegisters = GenerateAndAllocateRegisters_new(c);
        GenerateAndAllocateRegisters_prepareForGeneration(c->generateAndAllocateRegisters);
    }
}

/// B3::PCToOriginMap::appendItem. A second item at the same place takes that of the first.
static void appendOrigin(AirCode *c, Label label, B3Origin origin)
{
    __auto_type map = &c->proc->pcToOriginMap;
    if (map->size && Vector_last(map).label.offset == label.offset)
        Vector_last(map).origin = origin;
    else
        Vector_append(c->arena, map, (B3OriginRange){ label, origin });
}
static void recordOrigin(AirCode *c, MacroAssembler *jit, const AirInst *inst)
{
    if (c->preserveB3Origins)
        appendOrigin(c, Air_labelIgnoringWatchpoints(jit), inst->origin ? inst->origin->origin : NULL);
}

static void linkJump(AirGenerationContext *context, MacroAssembler *jit, Jump jump, const AirBasicBlock *target)
{
    if (context->isBound[target->index])
        Jump_linkTo(jit, jump, context->blockLabels[target->index]);
    else
        JumpList_append(jit, &context->blockJumps[target->index], jump);
}
static void linkTerminalJump(AirGenerationContext *context, MacroAssembler *jit, Jump jump)
{
    const AirBasicBlock *block = context->currentBlock;
    Air_check(block->successors.size == 1 || block->successors.size == 2, "a jump out of a block without a way, or with more than two");
    linkJump(context, jit, jump, block->successors.data[0].block);
    if (block->successors.size == 2 && block->successors.data[1].block != context->nextBlock)
        linkJump(context, jit, MacroAssembler_jump(jit), block->successors.data[1].block);
}

static void startBlock(AirGenerationContext *context, MacroAssembler *jit, AirBasicBlock *block)
{
    context->currentBlock = block;
    context->nextBlock = AirCode_findNextBlock(context->code, block);
    context->indexInBlock = UINT32_MAX;
    JumpList_link(jit, &context->blockJumps[block->index]);
    context->blockLabels[block->index] = MacroAssembler_label(jit);
    context->isBound[block->index] = true;
    Air_check(block->insts.size, "a block without a terminal");
}
static uint32_t entrypointIndex(const AirCode *c, const AirBasicBlock *block)
{
    Vector_for(&c->entrypoints, i) {
        if (c->entrypoints.data[i].block == block)
            return i;
    }
    return UINT32_MAX;
}
static void generatePrologue(AirGenerationContext *context, MacroAssembler *jit, uint32_t entrypoint)
{
    AirCode *c = context->code;
    Air_check(entrypoint < c->prologues.size, "an entrypoint without a prologue");
    c->prologues.data[entrypoint].run(jit, c, context, c->prologues.data[entrypoint].data);
}

#if __has_attribute(musttail) && __has_attribute(preserve_none)
#define MUST_TAIL_CALL __attribute__((musttail))
#define PRESERVE_NONE __attribute__((preserve_none))
typedef struct Handler Handler;
#define HANDLER_PARAMS AirInst *inst, AirInst *last, MacroAssembler *jit, AirGenerationContext *context, const Handler *handlers
#define HANDLER_ARGS inst, last, jit, context, handlers
struct Handler { PRESERVE_NONE void (*run)(HANDLER_PARAMS); };
typedef enum HandlerKind { Handler_Inst, Handler_NoCode, Handler_Patch, Handler_Jump, Handler_Return, Handler_Oops, Handler_TerminalBranch, Handler_Count } HandlerKind;

static HandlerKind handlerFor(uint32_t opcode)
{
    uint8_t attributes = airOpcodeAttributes[opcode];
    if (opcode == Air_Patch)
        return Handler_Patch;
    if (opcode == Air_Jump)
        return Handler_Jump;
    if (attributes & AirAttribute_return)
        return Handler_Return;
    if (opcode == Air_Oops)
        return Handler_Oops;
    if (attributes & AirAttribute_terminal)
        return Handler_TerminalBranch;
    return attributes & AirAttribute_nocode ? Handler_NoCode : Handler_Inst;
}
#define DISPATCH() MUST_TAIL_CALL return handlers[handlerFor(inst->opcode)].run(HANDLER_ARGS)
#define NEXT_INST() do { \
    Air_check(inst != last, "a block whose last instruction is no terminal"); \
    inst++; \
    DISPATCH(); \
} while (0)

static PRESERVE_NONE void generateNextBlock(HANDLER_PARAMS)
{
    AirBasicBlock *block = context->nextBlock;
    if (!block)
        return;
    startBlock(context, jit, block);
    uint32_t entrypoint = entrypointIndex(context->code, block);
    if (entrypoint != UINT32_MAX)
        generatePrologue(context, jit, entrypoint);
    inst = block->insts.data, last = inst + block->insts.size - 1;
    DISPATCH();
}
static PRESERVE_NONE void generateInst(HANDLER_PARAMS)
{
    Air_check(!Jump_isSet(AirInst_generate(inst, jit, context)), "a jump in the middle of a block");
    NEXT_INST();
}
static PRESERVE_NONE void generateNoCode(HANDLER_PARAMS) { NEXT_INST(); }
static PRESERVE_NONE void generatePatch(HANDLER_PARAMS)
{
    context->indexInBlock = (uint32_t)(inst - context->currentBlock->insts.data);
    Jump jump = AirInst_generate(inst, jit, context);
    if (inst == last) {
        if (Jump_isSet(jump))
            linkTerminalJump(context, jit, jump);
        MUST_TAIL_CALL return generateNextBlock(HANDLER_ARGS);
    }
    Air_check(!Jump_isSet(jump), "a jump in the middle of a block");
    NEXT_INST();
}
static PRESERVE_NONE void generateJump(HANDLER_PARAMS)
{
    const AirBasicBlock *to = context->currentBlock->successors.data[0].block;
    if (to != context->nextBlock)
        linkJump(context, jit, MacroAssembler_jump(jit), to);
    MUST_TAIL_CALL return generateNextBlock(HANDLER_ARGS);
}
static PRESERVE_NONE void generateReturn(HANDLER_PARAMS)
{
    AirCode_emitEpilogue(context->code, jit);
    MUST_TAIL_CALL return generateNextBlock(HANDLER_ARGS);
}
static PRESERVE_NONE void generateOops(HANDLER_PARAMS)
{
    AirInst_generate(inst, jit, context);
    MUST_TAIL_CALL return generateNextBlock(HANDLER_ARGS);
}
static PRESERVE_NONE void generateTerminalBranch(HANDLER_PARAMS)
{
    context->indexInBlock = (uint32_t)(inst - context->currentBlock->insts.data);
    Jump jump = AirInst_generate(inst, jit, context);
    Air_check(Jump_isSet(jump), "a branch without a jump");
    linkTerminalJump(context, jit, jump);
    MUST_TAIL_CALL return generateNextBlock(HANDLER_ARGS);
}
static const Handler plainHandlers[Handler_Count] = { { generateInst }, { generateNoCode }, { generatePatch }, { generateJump }, { generateReturn }, { generateOops }, { generateTerminalBranch } };

static PRESERVE_NONE void recordOriginAndDispatch(HANDLER_PARAMS)
{
    recordOrigin(context->code, jit, inst);
    MUST_TAIL_CALL return plainHandlers[handlerFor(inst->opcode)].run(HANDLER_ARGS);
}
static PRESERVE_NONE void generateJumpWithOrigins(HANDLER_PARAMS)
{
    if (context->currentBlock->successors.data[0].block != context->nextBlock)
        recordOrigin(context->code, jit, inst);
    MUST_TAIL_CALL return generateJump(HANDLER_ARGS);
}
static const Handler handlersWithOrigins[Handler_Count] = {
    { recordOriginAndDispatch }, { recordOriginAndDispatch }, { recordOriginAndDispatch }, { generateJumpWithOrigins }, { recordOriginAndDispatch }, { recordOriginAndDispatch },
    { recordOriginAndDispatch },
};

static bool generateByTailCalls(AirCode *c, MacroAssembler *jit, AirGenerationContext *context)
{
    if (c->disassembler || !Options.useAirTailCallCodeGenerator)
        return false;
    context->nextBlock = AirCode_findNextBlock(c, NULL);
    generateNextBlock(NULL, NULL, jit, context, c->preserveB3Origins ? handlersWithOrigins : plainHandlers);
    return true;
}
#else
static bool generateByTailCalls(AirCode *c, MacroAssembler *jit, AirGenerationContext *context) { return (void)c, (void)jit, (void)context, false; }
#endif

static Jump generateInstOfWalk(AirGenerationContext *context, MacroAssembler *jit, AirInst *inst)
{
    AirDisassembler *disassembler = context->code->disassembler;
    recordOrigin(context->code, jit, inst);
    Label start = Air_labelIgnoringWatchpoints(jit);
    Jump jump = { 0 };
    if (Air_isReturn((AirOpcode)inst->opcode))
        AirCode_emitEpilogue(context->code, jit);
    else
        jump = AirInst_generate(inst, jit, context);
    if (disassembler)
        AirDisassembler_addInst(disassembler, inst, start, Air_labelIgnoringWatchpoints(jit));
    return jump;
}
static void generateByWalk(AirCode *c, MacroAssembler *jit, AirGenerationContext *context)
{
    AirDisassembler *disassembler = c->disassembler;
    AirCode_forEachBlock(c, block) {
        startBlock(context, jit, block);
        if (disassembler)
            AirDisassembler_startBlock(disassembler, block);
        uint32_t entrypoint = entrypointIndex(c, block);
        if (entrypoint != UINT32_MAX) {
            if (disassembler)
                AirDisassembler_startEntrypoint(disassembler, jit);
            generatePrologue(context, jit, entrypoint);
            if (disassembler)
                AirDisassembler_endEntrypoint(disassembler, jit);
        }
        uint32_t last = block->insts.size - 1;
        for (uint32_t i = 0; i < last; i++) {
            context->indexInBlock = i;
            Air_check(!Jump_isSet(generateInstOfWalk(context, jit, &block->insts.data[i])), "a jump in the middle of a block");
        }
        context->indexInBlock = last;
        if (block->insts.data[last].opcode == Air_Jump && block->successors.data[0].block == context->nextBlock)
            continue;
        Jump jump = generateInstOfWalk(context, jit, &block->insts.data[last]);
        if (Jump_isSet(jump))
            linkTerminalJump(context, jit, jump);
    }
}

static void generateWithAlreadyAllocatedRegisters(AirCode *c, MacroAssembler *jit)
{
    bool before = MacroAssembler_beginDisallowScratch(jit);
    uint32_t numBlocks = c->blocks.size;
    AirGenerationContext context = { .code = c };
    context.blockLabels = Arena_allocate(c->arena, numBlocks * sizeof *context.blockLabels);
    context.isBound = Arena_allocate(c->arena, numBlocks * sizeof *context.isBound);
    context.blockJumps = Arena_allocate(c->arena, numBlocks * sizeof *context.blockJumps);
    if (!generateByTailCalls(c, jit, &context))
        generateByWalk(c, jit, &context);
    context.currentBlock = context.nextBlock = NULL;
    context.indexInBlock = UINT32_MAX;

    c->entrypointLabels.size = 0;
    Vector_for(&c->entrypoints, i)
        Vector_append(c->arena, &c->entrypointLabels, context.blockLabels[c->entrypoints.data[i].block->index]);
    appendOrigin(c, MacroAssembler_label(jit), NULL);
    if (c->disassembler)
        AirDisassembler_startLatePath(c->disassembler, jit);
    for (uint32_t i = 0; i < context.latePaths.size; i++) {
        AirLatePath path = context.latePaths.data[i];
        if (c->preserveB3Origins)
            appendOrigin(c, Air_labelIgnoringWatchpoints(jit), path.origin);
        path.run(jit, &context, path.data);
    }
    if (c->disassembler)
        AirDisassembler_endLatePath(c->disassembler, jit);
    appendOrigin(c, Air_labelIgnoringWatchpoints(jit), NULL);
    MacroAssembler_endScratchScope(jit, before);
}

void Air_generateCode(AirCode *c, MacroAssembler *jit)
{
    if (c->optLevel)
        generateWithAlreadyAllocatedRegisters(c, jit);
    else {
        Air_check(c->generateAndAllocateRegisters, "Air_prepareForGeneration comes first");
        GenerateAndAllocateRegisters_generate(c->generateAndAllocateRegisters, jit);
    }
}
