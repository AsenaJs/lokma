/// After dfg/DFGGraph.cpp (dump, dumpBlockHeader, dumpCodeOrigin), DFGNodeFlags.cpp, DFGEdge.cpp, DFGNode.cpp, DFGVariableAccessDataDump.cpp, DFGAvailability.cpp and bytecode/VirtualRegister.cpp,
/// InlineCallFrame.cpp of JavaScriptCore (two-clause BSD): the graph as text, line for line as there. What JavaScriptCore names out of the heap (a structure, a cell, a name) is here its address or number.
#include "dfg_abstract.h"
#include <inttypes.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

#define NAME(prefix, name) [prefix##name] = #name

static void printPointer(const void *p, FILE *out) { fprintf(out, "0x%" PRIxPTR, (uintptr_t)p); }
static void writeToFile(void *opaque, const char *text, size_t length) { fwrite(text, 1, length, opaque); }
static PrintStream streamOf(FILE *out) { return (PrintStream){ out, writeToFile }; }

void PrintStream_printf(PrintStream *out, const char *format, ...)
{
    char text[512];
    va_list arguments, again;
    va_start(arguments, format);
    va_copy(again, arguments);
    int length = vsnprintf(text, sizeof text, format, arguments);
    va_end(arguments);
    if (length < 0)
        abort();
    if ((size_t)length < sizeof text)
        out->write(out->opaque, text, (size_t)length);
    else {
        char *longText = malloc((size_t)length + 1);
        if (!longText)
            crashBecauseMemoryIsExhausted("PrintStream_printf");
        vsnprintf(longText, (size_t)length + 1, format, again);
        out->write(out->opaque, longText, (size_t)length);
        free(longText);
    }
    va_end(again);
}

static FILE *openText(char **text, size_t *size)
{
    FILE *out = open_memstream(text, size);
    if (!out)
        crashBecauseMemoryIsExhausted("DFGGraph_dump");
    return out;
}

static const char *comma(void) { return ", "; }

static void printVirtualRegister(VirtualRegister r, FILE *out)
{
    static const char *const header[] = { "callerFrame", "returnPC", "codeBlock", "callee", "argumentCountIncludingThis" };
    if (r == InvalidVirtualRegister)
        fputs("<invalid>", out);
    else if (r >= 0 && r < CallFrameSlot_thisArgument)
        fputs(header[r], out);
    else if (VirtualRegister_isConstant(r))
        fprintf(out, "const%u", VirtualRegister_toConstantIndex(r));
    else if (VirtualRegister_isLocal(r))
        fprintf(out, "loc%u", VirtualRegister_toLocal(r));
    else if (r == CallFrameSlot_thisArgument)
        fputs("this", out);
    else
        fprintf(out, "arg%u", VirtualRegister_toArgument(r));
}

static void printOperand(DFGOperand o, FILE *out)
{
    switch ((DFGOperandKind)o.kind) {
    case DFG_OPERAND_ARGUMENT:
        if (o.value)
            fprintf(out, "arg%d", o.value);
        else
            fputs("this", out);
        return;
    case DFG_OPERAND_LOCAL:
        fprintf(out, "loc%d", o.value);
        return;
    case DFG_OPERAND_TMP:
        fprintf(out, "tmp%d", o.value);
        return;
    }
    abort();
}

static void printBytecodeIndex(BytecodeIndex i, FILE *out)
{
    fprintf(out, "bc#%u", BytecodeIndex_offset(i));
    if (BytecodeIndex_checkpoint(i))
        fprintf(out, "cp#%u", BytecodeIndex_checkpoint(i));
}

/// CodeOrigin::inlineStack(): the outermost first.
static uint32_t inlineStack(CodeOrigin o, CodeOrigin *stack, uint32_t room)
{
    uint32_t depth = 1;
    for (const InlineCallFrame *f = o.inlineCallFrame; f; f = f->directCaller.inlineCallFrame)
        depth++;
    uint32_t i = depth;
    for (;;) {
        i--;
        if (i < room)
            stack[i] = o;
        if (!i)
            return depth;
        o = o.inlineCallFrame->directCaller;
    }
}

enum { printedInlineDepth = 64 };

static void printCodeOrigin(CodeOrigin o, FILE *out)
{
    if (!CodeOrigin_isSet(o)) {
        fputs("<none>", out);
        return;
    }
    CodeOrigin stack[printedInlineDepth];
    uint32_t depth = inlineStack(o, stack, printedInlineDepth);
    for (uint32_t i = 0; i < depth && i < printedInlineDepth; i++) {
        if (i)
            fputs(" --> ", out);
        if (stack[i].inlineCallFrame) {
            fputs(":<", out);
            printPointer(stack[i].inlineCallFrame->baselineCodeBlock, out);
            fputs(stack[i].inlineCallFrame->isClosureCall ? "> (closure) " : "> ", out);
        }
        printBytecodeIndex(stack[i].bytecodeIndex, out);
    }
}

static void printInlineCallFrame(const InlineCallFrame *f, FILE *out)
{
    static const char *const kinds[] = {
        NAME(InlineCallFrame_, Call), NAME(InlineCallFrame_, Construct), NAME(InlineCallFrame_, TailCall), NAME(InlineCallFrame_, CallVarargs), NAME(InlineCallFrame_, ConstructVarargs),
        NAME(InlineCallFrame_, TailCallVarargs), NAME(InlineCallFrame_, GetterCall), NAME(InlineCallFrame_, SetterCall), NAME(InlineCallFrame_, ProxyObjectLoadCall),
        NAME(InlineCallFrame_, ProxyObjectStoreCall), NAME(InlineCallFrame_, ProxyObjectInCall), NAME(InlineCallFrame_, ArraySortComparatorCall)
    };
    fputs(":<", out);
    printPointer(f->baselineCodeBlock, out);
    fputs(", ", out);
    printBytecodeIndex(f->directCaller.bytecodeIndex, out);
    fprintf(out, ", %s%s, numArgs+this = %u, numFixup = %u, stackOffset = %d (loc0 maps to ", kinds[f->kind], f->isClosureCall ? ", closure call" : ", known callee",
        f->argumentCountIncludingThis, f->argumentsWithFixupCount - f->argumentCountIncludingThis, f->stackOffset);
    printVirtualRegister(-1 + f->stackOffset, out);
    fputs(")>", out);
}

static void printNodeFlags(DFGNodeFlags flags, FILE *out)
{
    static const char *const results[] = { NULL, "JS", "Number", "Double", "Int32", "Int52", "Boolean", "Storage" };
    static const struct { DFGNodeFlags bit; const char *name; } ofResult[] = {
        { NodeBytecodeNeedsNegZero, "NeedsNegZero" }, { NodeBytecodeNeedsNaNOrInfinity, "NeedsNaNOrInfinity" }, { NodeBytecodeUsesAsOther, "UseAsOther" }
    }, others[] = {
        { NodeMayHaveDoubleResult, "MayHaveDoubleResult" }, { NodeMayHaveHeapBigIntResult, "MayHaveHeapBigIntResult" }, { NodeMayHaveNonNumericResult, "MayHaveNonNumericResult" },
        { NodeMayOverflowInt52, "MayOverflowInt52" }, { NodeMayOverflowInt32InBaseline, "MayOverflowInt32InBaseline" }, { NodeMayOverflowInt32InDFG, "MayOverflowInt32InDFG" },
        { NodeMayNegZeroInBaseline, "MayNegZeroInBaseline" }, { NodeMayNegZeroInDFG, "MayNegZeroInDFG" }, { NodeBytecodeUsesAsInt, "UseAsInt" },
        { NodeBytecodePrefersArrayIndex, "ReallyWantsInt" }, { NodeIsFlushed, "IsFlushed" }
    };
    const char *bar = "";
#define ITEM(text) (fprintf(out, "%s%s", bar, text), bar = "|")
    if (flags & NodeResultMask)
        ITEM(results[flags & NodeResultMask]);
    if (flags & NodeMustGenerate)
        ITEM("MustGen");
    if (flags & NodeHasVarArgs)
        ITEM("VarArgs");
    if (flags & NodeResultMask) {
        ITEM(flags & NodeBytecodeUsesAsNumber ? "PureNum" : "PureInt");
        for (uint32_t i = 0; i < sizeof ofResult / sizeof *ofResult; i++)
            if (flags & ofResult[i].bit)
                ITEM(ofResult[i].name);
    }
    for (uint32_t i = 0; i < sizeof others / sizeof *others; i++)
        if (flags & others[i].bit)
            ITEM(others[i].name);
#undef ITEM
    if (!*bar)
        fputs("<empty>", out);
}

void dumpNodeFlags(DFGNodeFlags flags, PrintStream *out)
{
    char *text;
    size_t size;
    FILE *file = openText(&text, &size);
    printNodeFlags(flags, file);
    fclose(file);
    out->write(out->opaque, text, size);
    free(text);
}

static bool flagsAreEmpty(DFGNodeFlags flags)
{
    return !(flags & (NodeResultMask | NodeMustGenerate | NodeHasVarArgs | NodeBehaviorMask | NodeBytecodeUsesAsInt | NodeBytecodePrefersArrayIndex | NodeIsFlushed));
}

static void printSpeculation(SpeculatedType type, FILE *out)
{
    char text[1024];
    dumpSpeculation(type, text, sizeof text);
    fputs(text, out);
}

static void printEdge(DFGEdge e, FILE *out)
{
    fprintf(out, "%s%s:%sD@%u", DFGEdge_isProved(e) ? "" : "Check:", DFG_useKindNames[DFGEdge_useKind(e)], DFGEdge_doesKill(e) ? "Kill:" : "", DFGEdge_node(e)->index);
}

static void printValue(JSValue v, FILE *out)
{
    if (v == ValueEmpty)
        fputs("<JSValue()>", out);
    else if (JSValue_isInt32(v))
        fprintf(out, "Int32: %d", JSValue_asInt32(v));
    else if (JSValue_isDouble(v))
        fprintf(out, "Double: %" PRIu64 ", %f", v - DoubleEncodeOffset, JSValue_asDouble(v));
    else if (JSValue_isCell(v)) {
        fputs("Cell: ", out);
        printPointer((const void *)(uintptr_t)v, out);
    } else if (v == ValueTrue || v == ValueFalse)
        fputs(v == ValueTrue ? "True" : "False", out);
    else if (v == ValueNull || v == ValueUndefined)
        fputs(v == ValueNull ? "Null" : "Undefined", out);
    else
        fprintf(out, "Bits: 0x%" PRIx64, v);
}

static void printFrozenValue(const DFGFrozenValue *f, FILE *out)
{
    if (JSValue_isCell(f->value))
        fputs(f->isStrong ? "Strong:" : "Weak:", out);
    printValue(f->value, out);
    if (f->structure) {
        fputs(", Structure: ", out);
        printPointer(f->structure, out);
    }
}

static void printLazyJSValue(const DFGLazyJSValue *v, FILE *out)
{
    if (v->kind == DFG_KnownValue) {
        printFrozenValue(v->value, out);
        return;
    }
    fputs("Lazy:KnownString(", out);
    printPointer(v->letters, out);
    fputc(')', out);
}

static void printStructureSet(const StructureSet *set, FILE *out)
{
    fputc('[', out);
    for (uint32_t i = 0; i < set->size; i++) {
        fputs(i ? ", " : "", out);
        printPointer(set->list[i], out);
    }
    fputc(']', out);
}

static void printArrayMode(DFGArrayMode m, FILE *out)
{
    static const char *const types[] = {
        NAME(Array_, SelectUsingPredictions), NAME(Array_, SelectUsingArguments), NAME(Array_, Unprofiled), NAME(Array_, ForceExit), NAME(Array_, Generic), NAME(Array_, String), NAME(Array_, Undecided),
        NAME(Array_, Int32), NAME(Array_, Double), NAME(Array_, Contiguous), NAME(Array_, ArrayStorage), NAME(Array_, SlowPutArrayStorage), NAME(Array_, DirectArguments), NAME(Array_, ScopedArguments),
        NAME(Array_, Int8Array), NAME(Array_, Int16Array), NAME(Array_, Int32Array), NAME(Array_, Uint8Array), NAME(Array_, Uint8ClampedArray), NAME(Array_, Uint16Array), NAME(Array_, Uint32Array),
        NAME(Array_, Float16Array), NAME(Array_, Float32Array), NAME(Array_, Float64Array), NAME(Array_, BigInt64Array), NAME(Array_, BigUint64Array), NAME(Array_, AnyTypedArray)
    };
    static const char *const classes[] = {
        NAME(Array_, NonArray), NAME(Array_, OriginalNonArray), [Array_IsArray] = "Array", NAME(Array_, OriginalArray), NAME(Array_, OriginalNonCopyOnWriteArray), NAME(Array_, OriginalCopyOnWriteArray),
        NAME(Array_, PossiblyArray)
    };
    static const char *const speculations[] = { NAME(Array_, InBoundsSaneChain), NAME(Array_, InBounds), NAME(Array_, ToHole), NAME(Array_, OutOfBoundsSaneChain), NAME(Array_, OutOfBounds) };
    fprintf(out, "%s+%s+%s+%s+%s%s%s", types[m.type], classes[m.arrayClass], speculations[m.speculation], m.conversion == Array_AsIs ? "AsIs" : "Convert", m.action == Array_Read ? "Read" : "Write",
        m.mayBeLargeTypedArray ? "+LargeTypedArray" : "", m.mayBeResizable ? "+ResizableOrGrowableSharedTypedArray" : "");
}

static const char *flushFormatName(DFGFlushFormat f)
{
    switch (f) {
    case DeadFlush: return "DeadFlush";
    case FlushedInt32: return "FlushedInt32";
    case FlushedInt52: return "FlushedInt52";
    case FlushedDouble: return "FlushedDouble";
    case FlushedCell: return "FlushedCell";
    case FlushedBoolean: return "FlushedBoolean";
    case FlushedJSValue: return "FlushedJSValue";
    case ConflictingFlush: return "ConflictingFlush";
    }
    abort();
}

static void printVariableAccessData(const DFGGraph *g, DFGVariableAccessData *v, FILE *out)
{
    uint32_t index = 0;
    while (index < g->variableAccessData.size && g->variableAccessData.data[index] != v)
        index++;
    if (index == g->variableAccessData.size)
        abort();
    do {
        fputc('A' + (int)(index % 26), out);
        index /= 26;
    } while (index);
    if (v->shouldNeverUnbox)
        fputc('!', out);
    else if (!DFGVariableAccessData_shouldUnboxIfPossible(v))
        fputc('~', out);
    printSpeculation(v->prediction, out);
    fprintf(out, "/%s", flushFormatName(DFGVariableAccessData_flushFormat(v)));
}

static void printCount(float value, FILE *out)
{
    char text[64];
    int length = snprintf(text, sizeof text, "%f", (double)value);
    if (length > 0 && (size_t)length < sizeof text && strtof(text, NULL) == value)
        fputs(text, out);
    else
        fprintf(out, "%.9g", (double)value);
}

static void printBranchTarget(const DFGBranchTarget *t, FILE *out)
{
    if (!t->block)
        return;
    fprintf(out, "#%u", t->block->index);
    if (!isnan(t->count)) {
        fputs("/w:", out);
        printCount(t->count, out);
    }
}

static const char *promotedLocationName(DFGPromotedLocationKind kind)
{
#define ONE(name) case name: return #name;
    switch (kind) {
    ONE(InvalidPromotedLocationKind) ONE(ActivationScopePLoc) ONE(ActivationSymbolTablePLoc) ONE(ArgumentCountPLoc) ONE(ArgumentPLoc) ONE(ArgumentsCalleePLoc) ONE(ArrayButterflyPLoc)
    ONE(ArrayIndexedPropertyPLoc) ONE(ArrayButterflyPublicLengthPLoc) ONE(ClosureVarPLoc) ONE(InternalFieldObjectPLoc) ONE(FunctionActivationPLoc) ONE(FunctionExecutablePLoc)
    ONE(IndexedPropertyPLoc) ONE(NamedPropertyPLoc) ONE(StructurePLoc) ONE(PublicLengthPLoc) ONE(VectorLengthPLoc) ONE(SpreadPLoc) ONE(NewArrayWithSpreadArgumentPLoc)
    ONE(NewArrayBufferPLoc) ONE(RegExpObjectRegExpPLoc) ONE(RegExpObjectLastIndexPLoc)
    }
#undef ONE
    abort();
}

static void printPutCases(uint32_t identifierNumber, const DFGMultiPutByOffsetCase *cases, uint32_t count, FILE *out)
{
    fprintf(out, ", id%u", identifierNumber);
    for (uint32_t i = 0; i < count; i++) {
        fputs(cases[i].isTransition ? ", <Transition: " : ", <Replace: ", out);
        printStructureSet(&cases[i].oldStructures, out);
        if (cases[i].isTransition) {
            fputs(" -> ", out);
            printPointer(cases[i].newStructure, out);
        }
        fprintf(out, ", offset = %d>", cases[i].offset);
    }
}

static void printAccessData(DFGGraph *g, const DFGNode *node, FILE *out)
{
    if (DFGNode_hasStorageAccessData(node)) {
        const DFGStorageAccessData *data = DFGNode_storageAccessData(node);
        fprintf(out, ", id%u, %d", data->identifierNumber, data->offset);
    }
    if (node->op == DFG_MultiGetByOffset) {
        static const char *const methods[] = { [DFG_MethodInvalid] = "<none>", [DFG_MethodConstant] = "Constant", [DFG_MethodLoad] = "Load", [DFG_MethodLoadFromPrototype] = "LoadFromPrototype" };
        const DFGMultiGetByOffsetData *data = DFGNode_multiGetByOffsetData(node);
        fprintf(out, ", id%u", data->identifierNumber);
        Vector_for(&data->cases, i) {
            const DFGGetByOffsetMethod *method = &data->cases.data[i].method;
            fputs(comma(), out);
            printStructureSet(&data->cases.data[i].set, out);
            fprintf(out, ":%s(", methods[method->kind]);
            if (method->kind == DFG_MethodConstant || method->kind == DFG_MethodLoadFromPrototype)
                printFrozenValue(method->constantOrPrototype, out);
            if (method->kind == DFG_MethodLoad || method->kind == DFG_MethodLoadFromPrototype)
                fprintf(out, "%s%d", method->kind == DFG_MethodLoad ? "" : ", ", method->offset);
            fputc(')', out);
        }
    }
    if (node->op == DFG_MultiPutByOffset) {
        const DFGMultiPutByOffsetData *data = DFGNode_multiPutByOffsetData(node);
        printPutCases(data->identifierNumber, data->cases.data, data->cases.size, out);
    }
    if (node->op == DFG_MultiDeleteByOffset) {
        const DFGMultiDeleteByOffsetData *data = DFGNode_multiDeleteByOffsetData(node);
        printPutCases(data->identifierNumber, data->cases.data, data->cases.size, out);
    }
    if (node->op == DFG_MatchStructure) {
        const DFGMatchStructureData *data = DFGNode_matchStructureData(node);
        Vector_for(&data->variants, i) {
            fputs(comma(), out);
            printPointer(data->variants.data[i].structure, out);
            fprintf(out, "=>%s", data->variants.data[i].result ? "true" : "false");
        }
    }
    if (DFGNode_hasVariableAccessData(node, g)) {
        DFGVariableAccessData *v = DFGNode_variableAccessData(node);
        if (v) {
            fputs(comma(), out);
            printOperand(v->operand, out);
            fputc('(', out);
            printVariableAccessData(g, v, out);
            fputc(')', out);
            if (v->machineLocal != InvalidVirtualRegister) {
                fputs(", machine:", out);
                printVirtualRegister(v->machineLocal, out);
            }
        }
    }
    if (DFGNode_hasStackAccessData(node)) {
        const DFGStackAccessData *data = DFGNode_stackAccessData(node);
        fputs(comma(), out);
        printOperand(data->operand, out);
        if (data->machineLocal != InvalidVirtualRegister) {
            fputs(", machine:", out);
            printVirtualRegister(data->machineLocal, out);
        }
        fprintf(out, ", %s", flushFormatName((DFGFlushFormat)data->format));
    }
    if (DFGNode_hasUnlinkedOperand(node)) {
        fputs(comma(), out);
        printOperand(DFGNode_unlinkedOperand(node), out);
    }
}

static void printVarargsData(const DFGNode *node, FILE *out)
{
    if (DFGNode_hasCallVarargsData(node))
        fprintf(out, ", firstVarArgOffset = %d", DFGNode_callVarargsData(node)->firstVarArgOffset);
    if (!DFGNode_hasLoadVarargsData(node))
        return;
    const DFGLoadVarargsData *data = DFGNode_loadVarargsData(node);
    const struct { const char *name; VirtualRegister r; bool always; } registers[] = {
        { "start", data->start, true }, { "count", data->count, true }, { "machineStart", data->machineStart, false }, { "machineCount", data->machineCount, false }
    };
    for (uint32_t i = 0; i < 4; i++) {
        if (!registers[i].always && registers[i].r == InvalidVirtualRegister)
            continue;
        fprintf(out, ", %s = ", registers[i].name);
        printVirtualRegister(registers[i].r, out);
    }
    fprintf(out, ", offset = %u, mandatoryMinimum = %u, limit = %u", data->offset, data->mandatoryMinimum, data->limit);
}

static void printOperandsOfHeap(const DFGNode *node, FILE *out)
{
    if (DFGNode_hasStructureSet(node)) {
        fputs(comma(), out);
        printStructureSet(DFGNode_structureSet(node), out);
    }
    if (DFGNode_hasStructure(node)) {
        fputs(comma(), out);
        printPointer(DFGNode_structure(node), out);
    }
    if (DFGNode_hasTransition(node)) {
        const DFGTransition *t = DFGNode_transition(node);
        fputs(comma(), out);
        printPointer(t->previous, out);
        fputs(" -> ", out);
        printPointer(t->next, out);
    }
    if (DFGNode_hasCellOperand(node)) {
        const DFGFrozenValue *f = DFGNode_cellOperand(node);
        fputs(comma(), out);
        if (!f || !JSValue_isCell(f->value)) {
            fputs("invalid cell operand: ", out);
            printValue(f ? f->value : ValueEmpty, out);
        } else
            printPointer((const void *)(uintptr_t)f->value, out);
    }
}

static void printTargets(const DFGNode *node, FILE *out)
{
    static const char *const kinds[] = { [DFG_SwitchImm] = "SwitchImm", [DFG_SwitchChar] = "SwitchChar", [DFG_SwitchString] = "SwitchString", [DFG_SwitchCell] = "SwitchCell" };
    if (node->op == DFG_Jump)
        fprintf(out, ", T:#%u", DFGNode_targetBlock(node)->index);
    if (node->op == DFG_Branch) {
        fputs(", T:", out);
        printBranchTarget(&DFGNode_branchData(node)->taken, out);
        fputs(", F:", out);
        printBranchTarget(&DFGNode_branchData(node)->notTaken, out);
    }
    if (node->op == DFG_Switch) {
        const DFGSwitchData *data = DFGNode_switchData(node);
        fprintf(out, ", %s", kinds[data->kind]);
        Vector_for(&data->cases, i) {
            fputs(comma(), out);
            printLazyJSValue(&data->cases.data[i].value, out);
            fputc(':', out);
            printBranchTarget(&data->cases.data[i].target, out);
        }
        fputs(", default:", out);
        printBranchTarget(&data->fallThrough, out);
    }
    if (node->op == DFG_EntrySwitch) {
        const DFGEntrySwitchData *data = DFGNode_entrySwitchData(node);
        Vector_for(&data->cases, i)
            fprintf(out, ", #%u", data->cases.data[i]->index);
    }
}

static void printOrigin(const DFGNode *node, FILE *out)
{
    CodeOrigin semantic = node->origin.semantic, forExit = node->origin.forExit;
    if (CodeOrigin_isSet(semantic)) {
        fputs(comma(), out);
        printBytecodeIndex(semantic.bytecodeIndex, out);
        if ((semantic.inlineCallFrame != forExit.inlineCallFrame || semantic.bytecodeIndex != forExit.bytecodeIndex) && CodeOrigin_isSet(forExit)) {
            fputs(", exit: ", out);
            printCodeOrigin(forExit, out);
        }
    }
    fputs(node->origin.exitOK ? ", ExitValid" : ", ExitInvalid", out);
    if (node->origin.wasHoisted)
        fputs(", WasHoisted", out);
}

static void indent(uint32_t depth, FILE *out) { fprintf(out, "%*s", (int)(depth * 2), ""); }

static bool hasEnumeratorMetadata(const DFGNode *node)
{
    return node->op == DFG_EnumeratorNextUpdateIndexAndMode || node->op == DFG_EnumeratorNextUpdatePropertyName || node->op == DFG_EnumeratorHasOwnProperty
        || node->op == DFG_EnumeratorInByVal;
}

static void dumpNode(DFGGraph *g, const DFGNode *node, FILE *out)
{
    static const char *const arithModes[] = {
        NAME(ArithMode_, NotSet), NAME(ArithMode_, Unchecked), NAME(ArithMode_, CheckOverflow), NAME(ArithMode_, CheckOverflowAndNegativeZero), NAME(ArithMode_, DoOverflow)
    };
    static const char *const roundingModes[] = { NAME(ArithRoundingMode_, Int32), NAME(ArithRoundingMode_, Int32WithNegativeZeroCheck), NAME(ArithRoundingMode_, Double) };
    bool mustGenerate = node->flags & NodeMustGenerate;
    indent(CodeOrigin_isSet(node->origin.semantic) ? inlineStack(node->origin.semantic, NULL, 0) - 1 : 0, out);
    fprintf(out, "%sD@%u:<%c%u:", node->index < 10 ? "   " : node->index < 100 ? "  " : " ", node->index, mustGenerate ? '!' : ' ', node->refCount - mustGenerate);
    if ((node->flags & NodeResultMask) && DFGNode_hasVirtualRegister(node))
        printVirtualRegister(node->virtualRegister, out);
    else
        fputc('-', out);
    fprintf(out, ">\t%s(", DFG_nodeNames[node->op]);

    char *rest = NULL;
    size_t size = 0;
    FILE *to = out;
    out = openText(&rest, &size);
    uint32_t count;
    const DFGEdge *edges = DFGGraph_children(g, (DFGNode *)node, &count);
    for (uint32_t i = 0; i < count; i++) {
        if (!edges[i].word)
            continue;
        fputs(comma(), out);
        printEdge(edges[i], out);
    }
    if (!flagsAreEmpty(node->flags)) {
        fputs(comma(), out);
        printNodeFlags(node->flags, out);
    }
    if (node->prediction) {
        fputs(comma(), out);
        printSpeculation(node->prediction, out);
    }
    if (DFGNode_hasArrayMode(node)) {
        fputs(comma(), out);
        printArrayMode(DFGNode_arrayMode(node), out);
    }
    if (DFGNode_hasArrayModes(node))
        fprintf(out, ", ArrayModes:0x%x", DFGNode_multiByValData(node)->arrayModes);
    if (node->op == DFG_ArithUnary)
        fprintf(out, ", Type:%u", (uint32_t)node->opInfo);
    if (DFGNode_hasArithMode(node))
        fprintf(out, ", %s", arithModes[node->opInfo]);
    if (DFGNode_hasArithRoundingMode(node))
        fprintf(out, ", Rounding:%s", roundingModes[node->opInfo]);
    if (node->op == DFG_ValueRep && node->opInfo)
        fputs(", BoxesIntegralDoubleAsInt32", out);
    if (node->op == DFG_GetClosureVar || node->op == DFG_PutClosureVar)
        fprintf(out, ", scope%u", (uint32_t)node->opInfo);
    if (node->op == DFG_GetFromArguments || node->op == DFG_PutToArguments)
        fprintf(out, ", capturedArgument%u", (uint32_t)node->opInfo);
    if (node->op == DFG_GetArgument)
        fprintf(out, ", %u", (uint32_t)node->opInfo);
    if (node->op == DFG_GetGlobalVar || node->op == DFG_GetGlobalLexicalVariable || node->op == DFG_PutGlobalVariable) {
        fputs(", global(", out);
        printPointer(DFGNode_variablePointer(node), out);
        fputc(')', out);
    }
    if (DFGNode_hasIdentifier(node) && DFGNode_identifierNumber(node) != UINT32_MAX)
        fprintf(out, ", id%u", DFGNode_identifierNumber(node));
    if (DFGNode_hasCacheableIdentifier(node) && DFGNode_cacheableIdentifier(node).bits)
        fprintf(out, ", cachable-id {0x%" PRIxPTR "}", DFGNode_cacheableIdentifier(node).bits);
    if (DFGNode_hasGetByIdData(node)) {
        static const char *const cacheTypes[] = {
            NAME(CacheType_, Unset), NAME(CacheType_, GetByIdSelf), NAME(CacheType_, GetByIdPrototype), NAME(CacheType_, PutByIdReplace), NAME(CacheType_, InByIdSelf), NAME(CacheType_, Stub),
            NAME(CacheType_, ArrayLength), NAME(CacheType_, StringLength)
        };
        fprintf(out, ", %s", cacheTypes[DFGNode_getByIdData(node)->cacheType]);
    }
    if (node->op == DFG_PutHint)
        fprintf(out, ", %s(%u)", promotedLocationName((DFGPromotedLocationKind)node->opInfo), (uint32_t)node->opInfo2);
    printOperandsOfHeap(node, out);
    printAccessData(g, node, out);
    if (DFGNode_hasVectorLengthHint(node))
        fprintf(out, ", vectorLengthHint = %u", DFGNode_vectorLengthHint(node));
    if (node->op == DFG_LazyJSConstant) {
        fputs(comma(), out);
        printLazyJSValue(DFGNode_lazyJSValue(node), out);
    }
    if (DFGNode_hasIndexingType(node))
        fprintf(out, ", IndexingType:0x%x", DFGNode_indexingMode(node));
    if (node->op == DFG_Upsilon)
        fprintf(out, ", ^%u", DFGNode_phi(node)->index);
    if (node->op == DFG_NotifyWrite || node->op == DFG_ConstantStoragePointer) {
        fputs(comma(), out);
        printPointer(DFGNode_storagePointer(node), out);
    }
    if (DFGNode_hasObjectMaterializationData(node)) {
        const DFGObjectMaterializationData *data = DFGNode_objectMaterializationData(node);
        fputs(", [", out);
        Vector_for(&data->properties, i)
            fprintf(out, "%s%s(%u)", i ? ", " : "", promotedLocationName((DFGPromotedLocationKind)data->properties.data[i].kind), data->properties.data[i].info);
        fputc(']', out);
    }
    printVarargsData(node, out);
    if (node->op == DFG_GetInternalField || node->op == DFG_PutInternalField)
        fprintf(out, ", internalFieldIndex = %u", (uint32_t)node->opInfo);
    if (DFGNode_hasIntrinsic(node))
        fprintf(out, ", intrinsic = %u", (uint32_t)node->opInfo);
    if (DFGNode_isConstant(node)) {
        fputs(comma(), out);
        printFrozenValue(DFGNode_constant(node), out);
    }
    if (hasEnumeratorMetadata(node))
        fprintf(out, ", enumeratorModes = %u", (uint32_t)node->opInfo2);
    if (node->op == DFG_ExtractFromTuple)
        fprintf(out, ", <<%u", (uint32_t)node->opInfo);
    printTargets(node, out);
    PrintStream stream = streamOf(out);
    DFGGraph_dumpEffects(g, node, &stream);
    printOrigin(node, out);
    fclose(out);
    out = to;
    fputs(rest + 2, out);
    free(rest);
    fputc(')', out);
    if (DFGNode_hasVariableAccessData(node, g) && DFGNode_variableAccessData(node)) {
        fputs("  predicting ", out);
        printSpeculation(DFGNode_variableAccessData(node)->prediction, out);
    } else if (DFGNode_hasHeapPrediction(node)) {
        fputs("  predicting ", out);
        printSpeculation(DFGNode_getHeapPrediction(node), out);
    }
    fputc('\n', out);
}

static void dumpCodeOriginChange(const DFGNode **previous, const DFGNode *node, FILE *out)
{
    if (!CodeOrigin_isSet(node->origin.semantic))
        return;
    const DFGNode *before = *previous;
    *previous = node;
    if (!before || before->origin.semantic.inlineCallFrame == node->origin.semantic.inlineCallFrame)
        return;
    CodeOrigin from[printedInlineDepth], to[printedInlineDepth];
    uint32_t fromSize = inlineStack(before->origin.semantic, from, printedInlineDepth), toSize = inlineStack(node->origin.semantic, to, printedInlineDepth);
    if (fromSize > printedInlineDepth || toSize > printedInlineDepth)
        return;
    uint32_t same = 0;
    while (same < fromSize && same < toSize && from[same].inlineCallFrame == to[same].inlineCallFrame)
        same++;
    for (uint32_t i = fromSize; i-- > same;) {
        indent(i, out);
        fputs("<-- ", out);
        printInlineCallFrame(from[i].inlineCallFrame, out);
        fputc('\n', out);
    }
    for (uint32_t i = same; i < toSize; i++) {
        indent(i, out);
        fputs("--> ", out);
        printInlineCallFrame(to[i].inlineCallFrame, out);
        fputc('\n', out);
    }
}

typedef struct Numbering { bool hasRoot; } Numbering;

static int byNumber(const void *a, const void *b)
{
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return x < y ? -1 : x > y;
}

static uint32_t nodeOf(Numbering n, uint32_t block) { return n.hasRoot ? SingleRootGraph_node(block) : block; }

static void printNodes(const char *title, Numbering n, NodeList *nodes, FILE *out)
{
    fprintf(out, "  %s: ", title);
    if (nodes->size)
        qsort(nodes->data, nodes->size, sizeof *nodes->data, byNumber);
    const char *separator = "";
    Vector_for(nodes, i) {
        if (n.hasRoot && !nodes->data[i]) {
            fputs("#root ", out);
            continue;
        }
        fprintf(out, "%s#%u", separator, n.hasRoot ? SingleRootGraph_block(nodes->data[i]) : nodes->data[i]);
        separator = " ";
    }
    fputc('\n', out);
    nodes->size = 0;
}

static bool terminalsAreValid(const DFGGraph *g)
{
    Vector_for(&g->blocks, i) {
        if (g->blocks.data[i] && !DFGBasicBlock_terminal(g->blocks.data[i], NULL))
            return false;
    }
    return true;
}

static void dumpDominators(DFGGraph *g, const Dominators *d, Numbering n, uint32_t block, FILE *out)
{
    NodeList nodes = { 0 }, self = { 0 };
    uint32_t node = nodeOf(n, block);
    for (uint32_t at = node; at != NoNode; at = Dominators_idom(d, at))
        Vector_append(g->arena, &nodes, at);
    printNodes("Dominated by", n, &nodes, out);
    Dominators_blocksDominatedBy(g->arena, d, node, &nodes);
    printNodes("Dominates", n, &nodes, out);
    Dominators_dominanceFrontierOf(g->arena, d, node, &nodes);
    printNodes("Dominance Frontier", n, &nodes, out);
    Vector_append(g->arena, &self, node);
    Dominators_iteratedDominanceFrontier(g->arena, d, &self, &nodes);
    printNodes("Iterated Dominance Frontier", n, &nodes, out);
}

static void dumpBackwardsDominators(DFGGraph *g, uint32_t block, FILE *out)
{
    const Numbering n = { true };
    NodeList nodes = { 0 };
    for (uint32_t at = nodeOf(n, block); at != NoNode; at = Dominators_idom(g->backwardsDominators, at))
        Vector_append(g->arena, &nodes, at);
    printNodes("Backwards dominates by", n, &nodes, out);
    Dominators_blocksDominatedBy(g->arena, g->backwardsDominators, nodeOf(n, block), &nodes);
    printNodes("Backwards dominates", n, &nodes, out);
}

static void dumpNaturalLoops(DFGGraph *g, const NaturalLoops *loops, Numbering n, uint32_t block, FILE *out)
{
    const NaturalLoop *loop = NaturalLoops_headerOf(loops, nodeOf(n, block));
    if (loop) {
        NodeList nodes = { 0 };
        Vector_for(&loop->body, i)
            Vector_append(g->arena, &nodes, loop->body.data[i]);
        printNodes("Loop header, contains", n, &nodes, out);
    }
    loop = NaturalLoops_innerMostLoopOf(loops, nodeOf(n, block));
    if (!loop)
        return;
    fputs("  Containing loop headers:", out);
    for (; loop; loop = NaturalLoops_innerMostOuterLoop(loops, loop))
        fprintf(out, " #%u", n.hasRoot ? SingleRootGraph_block(loop->header) : loop->header);
    fputc('\n', out);
}

static void dumpAnalyses(DFGGraph *g, const DFGBasicBlock *b, FILE *out)
{
    const Numbering blocks = { false }, withRoot = { true };
    if (terminalsAreValid(g)) {
        if (g->ssaDominators)
            dumpDominators(g, g->ssaDominators, blocks, b->index, out);
        else if (g->cpsDominators)
            dumpDominators(g, g->cpsDominators, withRoot, b->index, out);
        if (g->backwardsDominators)
            dumpBackwardsDominators(g, b->index, out);
        if (g->controlEquivalenceAnalysis) {
            fputs("  Control equivalent to:", out);
            Vector_for(&g->blocks, i) {
                if (g->blocks.data[i] && DFGControlEquivalenceAnalysis_areEquivalent(g->controlEquivalenceAnalysis, b, g->blocks.data[i]))
                    fprintf(out, " #%u", i);
            }
            fputc('\n', out);
        }
    }
    if (g->ssaNaturalLoops)
        dumpNaturalLoops(g, g->ssaNaturalLoops, blocks, b->index, out);
    else if (g->cpsNaturalLoops)
        dumpNaturalLoops(g, g->cpsNaturalLoops, withRoot, b->index, out);
}

static void dumpBlockHeader(DFGGraph *g, DFGBasicBlock *b, FILE *out)
{
    fprintf(out, "Block #%u (", b->index);
    if (b->nodes.size)
        printCodeOrigin(b->nodes.data[0]->origin.semantic, out);
    fprintf(out, "):%s%s%s\n", b->isReachable ? "" : " (skipped)", b->isOSRTarget ? " (OSR target)" : "", b->isCatchEntrypoint ? " (Catch Entrypoint)" : "");
    if (!isnan(b->executionCount)) {
        fputs("  Execution count: ", out);
        printCount(b->executionCount, out);
        fputc('\n', out);
    }
    fputs("  Predecessors:", out);
    Vector_for(&b->predecessors, i)
        fprintf(out, " #%u", b->predecessors.data[i]->index);
    fputs("\n  Successors:", out);
    if (DFGBasicBlock_terminal(b, NULL)) {
        uint32_t count = DFGBasicBlock_numSuccessors(b);
        for (uint32_t i = 0; i < count; i++)
            fprintf(out, " #%u", (*DFGBasicBlock_successor(b, i))->index);
    } else
        fputs(" <invalid>", out);
    fputc('\n', out);
    dumpAnalyses(g, b, out);
    if (!b->phis.size)
        return;
    fputs("  Phi Nodes:", out);
    Vector_for(&b->phis, i) {
        const DFGNode *phi = b->phis.data[i];
        fprintf(out, " D@%u<", phi->index);
        if (DFGNode_variableAccessData(phi))
            printOperand(DFGNode_variableAccessData(phi)->operand, out);
        fprintf(out, ",%u", phi->refCount);
        if (!flagsAreEmpty(phi->flags)) {
            fputs(comma(), out);
            printNodeFlags(phi->flags, out);
        }
        fputs(">->(", out);
        for (uint32_t c = 0; c < 3 && phi->children.child[c].word; c++)
            fprintf(out, "%sD@%u", c ? ", " : "", DFGEdge_node(phi->children.child[c])->index);
        fputs(i + 1 < b->phis.size ? ")," : ")", out);
    }
    fputc('\n', out);
}

static void dumpVarLinks(const DFGGraph *g, DFGNode *const *variables, FILE *out)
{
    const char *space = "";
    fputs("  Var Links: ", out);
    for (uint32_t i = g->operands.arguments; i--;) {
        if (variables[i]) {
            fprintf(out, "%sarg%u:D@%u", space, i, variables[i]->index);
            space = " ";
        }
    }
    for (uint32_t i = g->operands.arguments; i < DFGOperandCounts_numberOfOperands(g->operands); i++) {
        if (!variables[i])
            continue;
        uint32_t local = i - g->operands.arguments;
        bool isTmp = local >= g->operands.locals;
        fprintf(out, "%s%s%u:D@%u", space, isTmp ? "tmp" : "loc", isTmp ? local - g->operands.locals : local, variables[i]->index);
        space = " ";
    }
    fputc('\n', out);
}

static uintptr_t projectionNode(DFGNodeFlowProjection p) { return p.word & ~(uintptr_t)1; }

static int byIndexOfNode(const void *a, const void *b)
{
    const DFGNode *x = (const DFGNode *)projectionNode(*(const DFGNodeFlowProjection *)a), *y = (const DFGNode *)projectionNode(*(const DFGNodeFlowProjection *)b);
    return x->index < y->index ? -1 : x->index > y->index;
}

static void dumpLive(DFGGraph *g, const DFGNodeFlowProjection *live, uint32_t count, FILE *out)
{
    fputs("  Live: ", out);
    if (count) {
        DFGNodeFlowProjection *sorted = Arena_allocate(g->arena, count * sizeof *sorted);
        memcpy(sorted, live, count * sizeof *sorted);
        qsort(sorted, count, sizeof *sorted, byIndexOfNode);
        for (uint32_t i = 0; i < count; i++)
            fprintf(out, sorted[i].word & 1 ? "%sshadow(D@%u)" : "%sD@%u", i ? ", " : "", ((const DFGNode *)projectionNode(sorted[i]))->index);
    }
    fputc('\n', out);
}

static void dumpVars(DFGGraph *g, const char *title, bool visited, const DFGAbstractValue *values, FILE *out)
{
    fprintf(out, "  %s: ", title);
    PrintStream stream = streamOf(out);
    if (visited && values)
        DFGGraph_dumpAbstractValues(g, values, &stream);
    else
        fputs("<empty>", out);
    fputc('\n', out);
}

static const char *clobberStateName(uint8_t state) { return state == DFG_StructuresAreWatched ? "StructuresAreWatched" : "StructuresAreClobbered"; }

static void dumpGraph(DFGGraph *g, const char *title, FILE *out)
{
    static const char *const fixpoint[] = { "BeforeFixpoint", "FixpointNotConverged", "FixpointConverged" };
    static const char *const forms[] = { "LoadStore", "ThreadedCPS", "SSA" };
    static const char *const directions[] = { "InvalidBranchDirection", "TakeTrue", "TakeFalse", "TakeBoth" };
    fprintf(out, "\nDFG for %s:\n  Fixpoint state: %s; Form: %s; Unification state: %s; Ref count state: %s\n", title, fixpoint[g->fixpointState], forms[g->form],
        g->unificationState == DFG_LocallyUnified ? "LocallyUnified" : "GloballyUnified", g->refCountState == DFG_EverythingIsLive ? "EverythingIsLive" : "ExactRefCount");
    if (g->form == DFG_SSA) {
        Vector_for(&g->argumentFormats, e) {
            fprintf(out, "  Argument formats for entrypoint index: %u : ", e);
            for (uint32_t i = 0; i < g->operands.arguments; i++)
                fprintf(out, "%s%s", i ? ", " : "", flushFormatName(g->argumentFormats.data[e][i]));
            fputc('\n', out);
        }
    } else {
        Vector_for(&g->rootToArguments, r) {
            fprintf(out, "  Arguments for block#%u: ", g->rootToArguments.data[r].root->index);
            for (uint32_t i = 0; i < g->operands.arguments; i++)
                fprintf(out, "%sD@%u", i ? ", " : "", g->rootToArguments.data[r].arguments[i]->index);
            fputc('\n', out);
        }
    }
    fputc('\n', out);
    const DFGNode *last = NULL;
    Vector_for(&g->blocks, b) {
        DFGBasicBlock *block = g->blocks.data[b];
        if (!block)
            continue;
        dumpBlockHeader(g, block, out);
        fprintf(out, "  States: %s%s%s\n", clobberStateName(block->cfaStructureClobberStateAtHead), block->cfaHasVisited ? "" : ", CurrentlyCFAUnreachable",
            block->intersectionOfCFAHasVisited ? "" : ", CFAUnreachable");
        if (g->form == DFG_SSA)
            dumpLive(g, block->ssa->liveAtHead.data, block->ssa->liveAtHead.size, out);
        else {
            dumpVars(g, "Vars Before", block->cfaHasVisited, block->valuesAtHead, out);
            dumpVars(g, "Intersected Vars Before", block->intersectionOfCFAHasVisited, block->intersectionOfPastValuesAtHead, out);
            dumpVarLinks(g, block->variablesAtHead, out);
        }
        Vector_for(&block->nodes, i) {
            dumpCodeOriginChange(&last, block->nodes.data[i], out);
            dumpNode(g, block->nodes.data[i], out);
        }
        fprintf(out, "  States: %s, %s%s\n", directions[block->cfaBranchDirection], clobberStateName(block->cfaStructureClobberStateAtTail), block->cfaDidFinish ? "" : ", CFAInvalidated");
        if (g->form == DFG_SSA)
            dumpLive(g, block->ssa->liveAtTail.data, block->ssa->liveAtTail.size, out);
        else {
            dumpVars(g, "Vars After", block->cfaHasVisited, block->valuesAtTail, out);
            dumpVarLinks(g, block->variablesAtTail, out);
        }
        fputc('\n', out);
    }
    fputs("GC Values:\n", out);
    Vector_for(&g->frozenValues, i) {
        if (!JSValue_isCell(g->frozenValues.data[i]->value))
            continue;
        fputs("    ", out);
        printFrozenValue(g->frozenValues.data[i], out);
        fputc('\n', out);
    }
}

void DFGGraph_dump(DFGGraph *g, const char *title) { dumpGraph(g, title, stderr); }

static char *keepText(DFGGraph *g, FILE *out, char **text, size_t *size)
{
    fclose(out);
    char *kept = Arena_allocate(g->arena, *size + 1);
    memcpy(kept, *text, *size);
    free(*text);
    return kept;
}

char *DFGGraph_toText(DFGGraph *g, const char *title)
{
    char *text;
    size_t size;
    FILE *out = openText(&text, &size);
    dumpGraph(g, title, out);
    return keepText(g, out, &text, &size);
}

char *DFGGraph_nodeToText(DFGGraph *g, const DFGNode *node)
{
    char *text;
    size_t size;
    FILE *out = openText(&text, &size);
    dumpNode(g, node, out);
    return keepText(g, out, &text, &size);
}
