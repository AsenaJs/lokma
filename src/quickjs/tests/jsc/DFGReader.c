/// DFG_readGraph(): a graph from the text of DFGGraph_dump(). For tests alone, never linked into a program. JavaScriptCore has no such reader; it mirrors dumpNode() and dumpGraph() of DFGDump.c line by line, so a
/// change there needs one here, and a line that it does not know is an error with its number.
///
/// What the text does not say is empty or a guess:
/// - Addresses (structures, cells, names, code) are the numbers of the text. Nothing may follow them.
/// - `operands` has room for the largest argument, local and temporary that the text names. `roots` are block 0 and the entrances of `catch`. A block begins at the bytecode of its first node.
/// - A Phi of CPS has the variable of its first child if that is of the same operand, else a new one behind all others. A piece of a variable that no node names has no operand.
/// - Holes among the children close up. The abstract values of CFA are not read: run CFA again.
/// - Not in the text at all: ECMAMode, attributes of accessors, GetPutInfo, inline capacity, tmpOffset and calleeRecovery of a frame, identifiers, profiles, wishes of the plan, availability.
#include "dfg_phases.h"
#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

typedef struct Reader {
    DFGGraph *g;
    const char *text, *p;
    bool isFirstItem, failed, hasOrigin;
    char *message;
    size_t room;
    CodeOrigin at;
    bool sawDominators, sawBackwards, sawEquivalence, sawLoops;
} Reader;

static void fail(Reader *r, const char *wanted)
{
    if (r->failed)
        return;
    r->failed = true;
    uint32_t line = 1;
    for (const char *c = r->text; c < r->p; c++)
        line += *c == '\n';
    snprintf(r->message, r->room, "line %u: %s expected at \"%.60s\"", line, wanted, r->p);
    r->p = "";
}

static bool isNext(const Reader *r, const char *what) { return !strncmp(r->p, what, strlen(what)); }
static bool eat(Reader *r, const char *what)
{
    if (!isNext(r, what))
        return false;
    r->p += strlen(what);
    return true;
}
static void need(Reader *r, const char *what)
{
    if (!eat(r, what))
        fail(r, what);
}
static uint64_t readNumber(Reader *r, int base)
{
    if ((base == 10 && (*r->p < '0' || *r->p > '9')) || (base == 16 && !((*r->p >= '0' && *r->p <= '9') || (*r->p >= 'a' && *r->p <= 'f') || (*r->p >= 'A' && *r->p <= 'F')))) {
        fail(r, "a number");
        return 0;
    }
    char *end;
    errno = 0;
    uint64_t result = strtoull(r->p, &end, base);
    if (end == r->p || errno == ERANGE)
        fail(r, "a number");
    else
        r->p = end;
    return result;
}
static uint32_t readUnsigned(Reader *r)
{
    uint64_t result = readNumber(r, 10);
    if (result > UINT32_MAX) {
        fail(r, "a 32-bit number");
        return 0;
    }
    return (uint32_t)result;
}
static int32_t readSigned(Reader *r)
{
    const char *p = *r->p == '-' ? r->p + 1 : r->p;
    if (*p < '0' || *p > '9') {
        fail(r, "a number");
        return 0;
    }
    char *end;
    errno = 0;
    long long result = strtoll(r->p, &end, 10);
    if (end == r->p || errno == ERANGE || result < INT32_MIN || result > INT32_MAX)
        fail(r, "a 32-bit signed number");
    else
        r->p = end;
    return (int32_t)result;
}
static void *readPointer(Reader *r)
{
    need(r, "0x");
    return (void *)(uintptr_t)readNumber(r, 16);
}
static float readFloat(Reader *r)
{
    char *end;
    float result = strtof(r->p, &end);
    if (end == r->p)
        fail(r, "a fraction");
    else
        r->p = end;
    return result;
}
static void nextLine(Reader *r)
{
    const char *end = strchr(r->p, '\n');
    r->p = end ? end + 1 : r->p + strlen(r->p);
}
static void *allocate(Reader *r, size_t size) { return Arena_allocate(r->g->arena, size); }
#define ALLOCATE(r, type) ((type *)allocate(r, sizeof(type)))

/// The next item of the list in the brackets of a node, if it begins with `what`.
static bool eatItem(Reader *r, const char *what)
{
    const char *before = r->p;
    if ((!r->isFirstItem && !eat(r, ", ")) || !eat(r, what)) {
        r->p = before;
        return false;
    }
    r->isFirstItem = false;
    return true;
}
static void needItem(Reader *r, const char *what)
{
    if (!eatItem(r, what))
        fail(r, *what ? what : "one more item");
}
static size_t lengthOfItem(const char *p) { return strcspn(p, ",)\n"); }

static uint32_t readName(Reader *r, const char *const *names, uint32_t count)
{
    uint32_t best = count;
    size_t length = 0;
    for (uint32_t i = 0; i < count; i++) {
        if (names[i] && strlen(names[i]) > length && isNext(r, names[i])) {
            best = i;
            length = strlen(names[i]);
        }
    }
    if (best == count) {
        fail(r, "a name");
        return 0;
    }
    r->p += length;
    return best;
}
#define NAME(prefix, name) [prefix##name] = #name
#define READ_NAME(r, names) readName(r, names, sizeof(names) / sizeof *(names))

static bool isSpeculation(SpeculatedType type, const char *text, size_t length)
{
    char printed[1024];
    dumpSpeculation(type, printed, sizeof printed);
    return strlen(printed) == length && !memcmp(printed, text, length);
}

static bool matchSpeculation(const char *text, size_t length, size_t at, SpeculatedType sum, SpeculatedType *result)
{
    static const SpeculatedType wholes[] = { SpecCell, SpecObject, SpecString, SpecStringResolved, SpecStringVar, SpecInt32Only, SpecBytecodeDouble, SpecInt52Any };
    if (at == length) {
        *result = sum;
        return isSpeculation(sum, text, length);
    }
    if (at && text[at] == '|')
        at++;
    for (uint32_t i = 0; i < 64 + sizeof wholes / sizeof *wholes; i++) {
        SpeculatedType part = i < 64 ? UINT64_C(1) << i : wholes[i - 64];
        char name[1024];
        dumpSpeculation(part, name, sizeof name);
        size_t size = strlen(name);
        if (size && size <= length - at && !memcmp(name, text + at, size) && matchSpeculation(text, length, at + size, sum | part, result))
            return true;
    }
    return false;
}

/// The kinds that dumpSpeculation() prints as this text.
static bool parseSpeculation(const char *text, size_t length, SpeculatedType *result)
{
    if (length > 7 && !memcmp(text, "Spec:0x", 7)) {
        *result = strtoull(text + 7, NULL, 16);
        return isSpeculation(*result, text, length);
    }
    static const SpeculatedType tops[] = { SpecNone, SpecBytecodeTop, SpecHeapTop, SpecFullTop };
    for (uint32_t i = 0; i < sizeof tops / sizeof *tops; i++) {
        if (isSpeculation(tops[i], text, length))
            return *result = tops[i], true;
    }
    return matchSpeculation(text, length, 0, 0, result);
}

static SpeculatedType readSpeculation(Reader *r, const char *until)
{
    SpeculatedType result = SpecNone;
    size_t length = strcspn(r->p, until);
    if (!parseSpeculation(r->p, length, &result))
        fail(r, "a kind of values");
    else
        r->p += length;
    return result;
}

static VirtualRegister readVirtualRegister(Reader *r)
{
    static const char *const header[] = { "callerFrame", "returnPC", "codeBlock", "callee", "argumentCountIncludingThis" };
    if (eat(r, "<invalid>"))
        return InvalidVirtualRegister;
    for (int32_t i = 0; i < 5; i++) {
        if (eat(r, header[i]))
            return i;
    }
    if (eat(r, "const"))
        return FirstConstantRegisterIndex + readSigned(r);
    if (eat(r, "loc"))
        return virtualRegisterForLocal(readUnsigned(r));
    if (eat(r, "this"))
        return CallFrame_thisArgumentOffset;
    need(r, "arg");
    return virtualRegisterForArgumentIncludingThis(readUnsigned(r));
}

static DFGOperand readOperand(Reader *r)
{
    if (eat(r, "this"))
        return (DFGOperand){ DFG_OPERAND_ARGUMENT, 0 };
    if (eat(r, "arg"))
        return (DFGOperand){ DFG_OPERAND_ARGUMENT, readSigned(r) };
    if (eat(r, "loc"))
        return (DFGOperand){ DFG_OPERAND_LOCAL, readSigned(r) };
    need(r, "tmp");
    return (DFGOperand){ DFG_OPERAND_TMP, readSigned(r) };
}

static BytecodeIndex readBytecodeIndex(Reader *r)
{
    need(r, "bc#");
    uint32_t offset = readUnsigned(r);
    return BytecodeIndex_make(offset, eat(r, "cp#") ? readUnsigned(r) : 0);
}

static InlineCallFrame *frameFor(Reader *r, CodeOrigin caller, const void *codeBlock)
{
    DFGGraph *g = r->g;
    Vector_for(&g->inlineCallFrames, i) {
        InlineCallFrame *f = g->inlineCallFrames.data[i];
        if (f->baselineCodeBlock == codeBlock && f->directCaller.inlineCallFrame == caller.inlineCallFrame && f->directCaller.bytecodeIndex == caller.bytecodeIndex)
            return f;
    }
    InlineCallFrame *f = ALLOCATE(r, InlineCallFrame);
    f->baselineCodeBlock = (CodeBlock *)codeBlock;
    f->directCaller = caller;
    f->argumentCountRegister = InvalidVirtualRegister;
    Vector_append(g->arena, &g->inlineCallFrames, f);
    return f;
}

static CodeOrigin readCodeOrigin(Reader *r)
{
    if (eat(r, "<none>"))
        return (CodeOrigin){ NULL, invalidBytecodeIndex };
    CodeOrigin result = { NULL, readBytecodeIndex(r) };
    while (eat(r, " --> :<")) {
        InlineCallFrame *f = frameFor(r, result, readPointer(r));
        need(r, "> ");
        f->isClosureCall = eat(r, "(closure) ");
        result = (CodeOrigin){ f, readBytecodeIndex(r) };
    }
    return result;
}

/// The line "--> :<...>" in front of the first node of a merged function.
static void readFrame(Reader *r)
{
    static const char *const kinds[] = {
        NAME(InlineCallFrame_, Call), NAME(InlineCallFrame_, Construct), NAME(InlineCallFrame_, TailCall), NAME(InlineCallFrame_, CallVarargs), NAME(InlineCallFrame_, ConstructVarargs),
        NAME(InlineCallFrame_, TailCallVarargs), NAME(InlineCallFrame_, GetterCall), NAME(InlineCallFrame_, SetterCall), NAME(InlineCallFrame_, ProxyObjectLoadCall),
        NAME(InlineCallFrame_, ProxyObjectStoreCall), NAME(InlineCallFrame_, ProxyObjectInCall), NAME(InlineCallFrame_, ArraySortComparatorCall)
    };
    need(r, ":<");
    const void *codeBlock = readPointer(r);
    need(r, ", ");
    InlineCallFrame *f = frameFor(r, (CodeOrigin){ r->at.inlineCallFrame, readBytecodeIndex(r) }, codeBlock);
    need(r, ", ");
    f->kind = (uint8_t)READ_NAME(r, kinds);
    f->isClosureCall = eat(r, ", closure call");
    if (!f->isClosureCall)
        need(r, ", known callee");
    need(r, ", numArgs+this = ");
    f->argumentCountIncludingThis = readUnsigned(r);
    need(r, ", numFixup = ");
    f->argumentsWithFixupCount = f->argumentCountIncludingThis + readUnsigned(r);
    need(r, ", stackOffset = ");
    f->stackOffset = readSigned(r);
    r->at.inlineCallFrame = f;
    nextLine(r);
}

static DFGNode *nodeOf(Reader *r)
{
    need(r, "D@");
    uint32_t index = readUnsigned(r);
    if (index < r->g->nodes.size && r->g->nodes.data[index])
        return r->g->nodes.data[index];
    fail(r, "the number of a node");
    return NULL;
}

static DFGBasicBlock *blockOf(Reader *r)
{
    need(r, "#");
    uint32_t index = readUnsigned(r);
    if (index < r->g->blocks.size && r->g->blocks.data[index])
        return r->g->blocks.data[index];
    fail(r, "the number of a block");
    return NULL;
}

static JSValue readValue(Reader *r)
{
    if (eat(r, "<JSValue()>"))
        return ValueEmpty;
    if (eat(r, "Int32: "))
        return JSValue_fromInt32(readSigned(r));
    if (eat(r, "Double: ")) {
        JSValue v = readNumber(r, 10) + DoubleEncodeOffset;
        need(r, ", ");
        r->p += strcspn(r->p, ",):\n");
        return v;
    }
    if (eat(r, "Cell: "))
        return (JSValue)(uintptr_t)readPointer(r);
    static const struct { const char *name; JSValue value; } names[] = { { "True", ValueTrue }, { "False", ValueFalse }, { "Null", ValueNull }, { "Undefined", ValueUndefined } };
    for (uint32_t i = 0; i < 4; i++) {
        if (eat(r, names[i].name))
            return names[i].value;
    }
    need(r, "Bits: 0x");
    return readNumber(r, 16);
}

static DFGFrozenValue *freeze(Reader *r, JSValue v, Structure *structure, bool isStrong, bool isListed)
{
    DFGGraph *g = r->g;
    bool isNew;
    uint64_t *place = HashMap_add(g->arena, &g->frozenValueMap, v, 0, &isNew);
    if (!isNew)
        return (DFGFrozenValue *)(uintptr_t)*place;
    DFGFrozenValue *f = ALLOCATE(r, DFGFrozenValue);
    *place = (uint64_t)(uintptr_t)f;
    *f = (DFGFrozenValue){ v, structure, isStrong };
    if (isListed)
        Vector_append(g->arena, &g->frozenValues, f);
    return f;
}

static DFGFrozenValue *readFrozenValue(Reader *r, bool isListed)
{
    bool isStrong = eat(r, "Strong:");
    if (!isStrong)
        eat(r, "Weak:");
    JSValue v = readValue(r);
    Structure *structure = eat(r, ", Structure: ") ? readPointer(r) : NULL;
    return freeze(r, v, structure, isStrong, isListed || !JSValue_isCell(v));
}

static DFGLazyJSValue readLazyJSValue(Reader *r)
{
    if (!eat(r, "Lazy:KnownString("))
        return (DFGLazyJSValue){ .kind = DFG_KnownValue, .value = readFrozenValue(r, false) };
    DFGLazyJSValue result = { .kind = DFG_KnownStringImpl, .letters = readPointer(r) };
    need(r, ")");
    return result;
}

static StructureSet readStructureSet(Reader *r)
{
    StructureSet set = { 0 };
    need(r, "[");
    while (!r->failed && !eat(r, "]")) {
        if (set.size)
            need(r, ", ");
        Structure *s = readPointer(r);
        if (set.size == set.capacity) {
            Structure **list = allocate(r, (set.capacity * 2 + 1) * sizeof *list);
            if (set.size)
                memcpy(list, set.list, set.size * sizeof *list);
            set.list = list;
            set.capacity = set.capacity * 2 + 1;
        }
        set.list[set.size++] = s;
    }
    return set;
}

static DFGArrayMode readArrayMode(Reader *r)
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
    static const char *const conversions[] = { NAME(Array_, AsIs), NAME(Array_, Convert) }, *const actions[] = { NAME(Array_, Read), NAME(Array_, Write) };
    DFGArrayMode m = { .word = 0 };
    m.type = (uint8_t)READ_NAME(r, types);
    need(r, "+");
    m.arrayClass = (uint8_t)READ_NAME(r, classes);
    need(r, "+");
    m.speculation = (uint8_t)READ_NAME(r, speculations);
    need(r, "+");
    m.conversion = READ_NAME(r, conversions) & 15;
    need(r, "+");
    m.action = READ_NAME(r, actions) & 1;
    m.mayBeLargeTypedArray = eat(r, "+LargeTypedArray");
    m.mayBeResizable = eat(r, "+ResizableOrGrowableSharedTypedArray");
    return m;
}

static DFGFlushFormat readFlushFormat(Reader *r)
{
    static const char *const names[] = {
        [DeadFlush] = "DeadFlush", [FlushedInt32] = "FlushedInt32", [FlushedInt52] = "FlushedInt52", [FlushedDouble] = "FlushedDouble", [FlushedCell] = "FlushedCell", [FlushedBoolean] = "FlushedBoolean",
        [FlushedJSValue] = "FlushedJSValue", [ConflictingFlush] = "ConflictingFlush"
    };
    return (DFGFlushFormat)READ_NAME(r, names);
}

/// "loc1(B~Int32/FlushedInt32)": the number in the list of all variables in letters, the lowest first. Without `~` or `!` the last capital begins the kind of values.
static DFGVariableAccessData *readVariable(Reader *r)
{
    DFGGraph *g = r->g;
    DFGOperand operand = readOperand(r);
    need(r, "(");
    size_t letters = strspn(r->p, "ABCDEFGHIJKLMNOPQRSTUVWXYZ");
    bool neverUnbox = r->p[letters] == '!', notProfitable = r->p[letters] == '~';
    if (!neverUnbox && !notProfitable && letters)
        letters--;
    if (!letters || letters > 5) {
        fail(r, "the letters of a variable");
        return NULL;
    }
    uint32_t index = 0;
    for (size_t i = letters; i--;)
        index = index * 26 + (uint32_t)(r->p[i] - 'A');
    r->p += letters + (neverUnbox || notProfitable);
    while (g->variableAccessData.size <= index)
        DFGGraph_addVariableAccessData(g, (DFGOperand){ DFG_OPERAND_LOCAL, 0 });
    DFGVariableAccessData *v = g->variableAccessData.data[index];
    v->operand = operand;
    v->shouldNeverUnbox = neverUnbox;
    v->isProfitableToUnbox = !neverUnbox && !notProfitable;
    v->prediction = readSpeculation(r, "/");
    need(r, "/");
    DFGFlushFormat format = readFlushFormat(r);
    v->doubleFormatState = format == FlushedDouble ? UsingDoubleFormat : EmptyDoubleFormatState;
    const SpeculatedType guesses[] = { v->prediction, SpecInt32Only, SpecInt52Any, SpecCell, SpecBoolean, SpecNone };
    for (uint32_t i = 0; i < sizeof guesses / sizeof *guesses; i++) {
        v->argumentAwarePrediction = guesses[i];
        if (DFGVariableAccessData_flushFormat(v) == format)
            break;
    }
    need(r, ")");
    if (eat(r, ", machine:"))
        v->machineLocal = readVirtualRegister(r);
    return v;
}

static bool readEdge(Reader *r, DFGEdge *edge)
{
    const char *before = r->p;
    bool wasFirst = r->isFirstItem;
    if (!eatItem(r, ""))
        return false;
    bool proved = !eat(r, "Check:");
    size_t length = strcspn(r->p, ":,)");
    uint32_t use = 0;
    while (use < DFG_USE_KIND_COUNT && (strlen(DFG_useKindNames[use]) != length || memcmp(DFG_useKindNames[use], r->p, length)))
        use++;
    const char *behind = r->p + length;
    bool kills = !strncmp(behind, ":Kill:D@", 8);
    if (use == DFG_USE_KIND_COUNT || (!kills && strncmp(behind, ":D@", 3))) {
        r->p = before;
        r->isFirstItem = wasFirst;
        return false;
    }
    r->p = behind + (kills ? 6 : 1);
    *edge = DFGEdge_withKillStatus(DFGEdge_withProofStatus(DFGEdge_make(nodeOf(r), (DFGUseKind)use), proved), kills);
    return true;
}

static DFGNodeFlags readFlags(Reader *r)
{
    static const struct { const char *name; DFGNodeFlags bits; } names[] = {
        { "JS", NodeResultJS }, { "Number", NodeResultNumber }, { "Double", NodeResultDouble }, { "Int32", NodeResultInt32 }, { "Int52", NodeResultInt52 }, { "Boolean", NodeResultBoolean }, { "Storage", NodeResultStorage },
        { "MustGen", NodeMustGenerate }, { "VarArgs", NodeHasVarArgs }, { "PureNum", NodeBytecodeUsesAsNumber }, { "PureInt", 0 }, { "NeedsNegZero", NodeBytecodeNeedsNegZero },
        { "NeedsNaNOrInfinity", NodeBytecodeNeedsNaNOrInfinity }, { "UseAsOther", NodeBytecodeUsesAsOther }, { "MayHaveDoubleResult", NodeMayHaveDoubleResult }, { "MayHaveHeapBigIntResult", NodeMayHaveHeapBigIntResult },
        { "MayHaveNonNumericResult", NodeMayHaveNonNumericResult }, { "MayOverflowInt52", NodeMayOverflowInt52 }, { "MayOverflowInt32InBaseline", NodeMayOverflowInt32InBaseline },
        { "MayOverflowInt32InDFG", NodeMayOverflowInt32InDFG }, { "MayNegZeroInBaseline", NodeMayNegZeroInBaseline }, { "MayNegZeroInDFG", NodeMayNegZeroInDFG }, { "UseAsInt", NodeBytecodeUsesAsInt },
        { "ReallyWantsInt", NodeBytecodePrefersArrayIndex }, { "IsFlushed", NodeIsFlushed }
    };
    const char *before = r->p;
    bool wasFirst = r->isFirstItem;
    DFGNodeFlags result = 0;
    if (!eatItem(r, ""))
        return 0;
    const char *item = r->p, *end = item + lengthOfItem(item);
    bool sawPure = false;
    while (r->p < end) {
        size_t length = strcspn(r->p, "|,)");
        uint32_t i = 0;
        while (i < sizeof names / sizeof *names && (strlen(names[i].name) != length || memcmp(names[i].name, r->p, length)))
            i++;
        if (i == sizeof names / sizeof *names)
            break;
        result |= names[i].bits;
        sawPure |= names[i].bits == NodeBytecodeUsesAsNumber || !names[i].bits;
        r->p += length + (r->p[length] == '|');
    }
    if (r->p >= end && !(result & NodeResultMask) == !sawPure)
        return result;
    r->p = before;
    r->isFirstItem = wasFirst;
    return 0;
}

static void readPrediction(Reader *r, DFGNode *node)
{
    const char *item = r->isFirstItem ? r->p : isNext(r, ", ") ? r->p + 2 : "";
    size_t length = lengthOfItem(item);
    if (length && parseSpeculation(item, length, &node->prediction)) {
        r->p = item + length;
        r->isFirstItem = false;
    }
}

static DFGBranchTarget readBranchTarget(Reader *r)
{
    if (!isNext(r, "#"))
        return (DFGBranchTarget){ .block = NULL, .count = NAN };
    DFGBranchTarget t = { .block = blockOf(r), .count = NAN };
    if (eat(r, "/w:"))
        t.count = readFloat(r);
    return t;
}

static DFGPromotedLocationDescriptor readPromotedLocation(Reader *r)
{
    static const char *const names[] = {
#define ONE(name) [name] = #name,
        ONE(InvalidPromotedLocationKind) ONE(ActivationScopePLoc) ONE(ActivationSymbolTablePLoc) ONE(ArgumentCountPLoc) ONE(ArgumentPLoc) ONE(ArgumentsCalleePLoc) ONE(ArrayButterflyPLoc)
        ONE(ArrayIndexedPropertyPLoc) ONE(ArrayButterflyPublicLengthPLoc) ONE(ClosureVarPLoc) ONE(InternalFieldObjectPLoc) ONE(FunctionActivationPLoc) ONE(FunctionExecutablePLoc)
        ONE(IndexedPropertyPLoc) ONE(NamedPropertyPLoc) ONE(StructurePLoc) ONE(PublicLengthPLoc) ONE(VectorLengthPLoc) ONE(SpreadPLoc) ONE(NewArrayWithSpreadArgumentPLoc)
        ONE(NewArrayBufferPLoc) ONE(RegExpObjectRegExpPLoc) ONE(RegExpObjectLastIndexPLoc)
#undef ONE
    };
    DFGPromotedLocationDescriptor d = { .kind = (uint8_t)READ_NAME(r, names) };
    need(r, "(");
    d.info = readUnsigned(r);
    need(r, ")");
    return d;
}

static DFGMultiPutByOffsetCase readPutCase(Reader *r)
{
    DFGMultiPutByOffsetCase c = { .isTransition = eat(r, "<Transition: ") };
    if (!c.isTransition)
        need(r, "<Replace: ");
    c.oldStructures = readStructureSet(r);
    if (c.isTransition) {
        need(r, " -> ");
        c.newStructure = readPointer(r);
    }
    need(r, ", offset = ");
    c.offset = readSigned(r);
    need(r, ">");
    return c;
}

static DFGGetByOffsetMethod readMethod(Reader *r)
{
    static const char *const methods[] = { [DFG_MethodInvalid] = "<none>", [DFG_MethodConstant] = "Constant", [DFG_MethodLoad] = "Load", [DFG_MethodLoadFromPrototype] = "LoadFromPrototype" };
    DFGGetByOffsetMethod m = { .kind = READ_NAME(r, methods) };
    need(r, "(");
    if (m.kind == DFG_MethodConstant || m.kind == DFG_MethodLoadFromPrototype)
        m.constantOrPrototype = readFrozenValue(r, false);
    if (m.kind == DFG_MethodLoadFromPrototype)
        need(r, ", ");
    if (m.kind == DFG_MethodLoad || m.kind == DFG_MethodLoadFromPrototype)
        m.offset = readSigned(r);
    need(r, ")");
    return m;
}

static uint64_t bitsOf(const void *p) { return (uint64_t)(uintptr_t)p; }

static void readNumbers(Reader *r, DFGNode *node)
{
    static const char *const arithModes[] = {
        NAME(ArithMode_, NotSet), NAME(ArithMode_, Unchecked), NAME(ArithMode_, CheckOverflow), NAME(ArithMode_, CheckOverflowAndNegativeZero), NAME(ArithMode_, DoOverflow)
    };
    static const char *const roundingModes[] = { NAME(ArithRoundingMode_, Int32), NAME(ArithRoundingMode_, Int32WithNegativeZeroCheck), NAME(ArithRoundingMode_, Double) };
    static const struct { uint16_t op; const char *prefix; } plain[] = {
        { DFG_ArithUnary, "Type:" }, { DFG_GetClosureVar, "scope" }, { DFG_PutClosureVar, "scope" }, { DFG_GetFromArguments, "capturedArgument" }, { DFG_PutToArguments, "capturedArgument" }, { DFG_GetArgument, "" }
    };
    if (DFGNode_hasArrayModes(node))
        node->opInfo = bitsOf(ALLOCATE(r, DFGMultiByValData));
    if (DFGNode_hasArrayMode(node)) {
        needItem(r, "");
        DFGNode_setArrayMode(node, readArrayMode(r));
    }
    if (DFGNode_hasArrayModes(node)) {
        needItem(r, "ArrayModes:0x");
        DFGNode_multiByValData(node)->arrayModes = (ArrayModes)readNumber(r, 16);
    }
    if (DFGNode_hasArithMode(node)) {
        needItem(r, "");
        node->opInfo = READ_NAME(r, arithModes);
    }
    if (DFGNode_hasArithRoundingMode(node)) {
        needItem(r, "Rounding:");
        node->opInfo = READ_NAME(r, roundingModes);
    }
    if (node->op == DFG_ValueRep)
        node->opInfo = eatItem(r, "BoxesIntegralDoubleAsInt32");
    for (uint32_t i = 0; i < sizeof plain / sizeof *plain; i++) {
        if (node->op != plain[i].op)
            continue;
        needItem(r, plain[i].prefix);
        node->opInfo = readUnsigned(r);
    }
    if (node->op == DFG_GetGlobalVar || node->op == DFG_GetGlobalLexicalVariable || node->op == DFG_PutGlobalVariable) {
        needItem(r, "global(");
        node->opInfo = bitsOf(readPointer(r));
        need(r, ")");
    }
}

static void readNames(Reader *r, DFGNode *node)
{
    static const char *const cacheTypes[] = {
        NAME(CacheType_, Unset), NAME(CacheType_, GetByIdSelf), NAME(CacheType_, GetByIdPrototype), NAME(CacheType_, PutByIdReplace), NAME(CacheType_, InByIdSelf), NAME(CacheType_, Stub), NAME(CacheType_, ArrayLength),
        NAME(CacheType_, StringLength)
    };
    if (DFGNode_hasIdentifier(node))
        node->opInfo = eatItem(r, "id") ? readUnsigned(r) : UINT32_MAX;
    CacheableIdentifier identifier = { 0 };
    if (DFGNode_hasCacheableIdentifier(node) && eatItem(r, "cachable-id {")) {
        identifier.bits = (uintptr_t)readPointer(r);
        need(r, "}");
    }
    if (DFGNode_hasGetByIdData(node)) {
        DFGGetByIdData *data = ALLOCATE(r, DFGGetByIdData);
        needItem(r, "");
        *data = (DFGGetByIdData){ identifier, (uint8_t)READ_NAME(r, cacheTypes), false };
        node->opInfo = bitsOf(data);
    } else if (node->op == DFG_CallCustomAccessorGetter || node->op == DFG_CallCustomAccessorSetter) {
        DFGCallCustomAccessorData *data = ALLOCATE(r, DFGCallCustomAccessorData);
        data->identifier = identifier;
        node->opInfo = bitsOf(data);
    } else if (DFGNode_hasCacheableIdentifier(node))
        node->opInfo = identifier.bits;
    if (node->op == DFG_PutHint) {
        needItem(r, "");
        DFGPromotedLocationDescriptor d = readPromotedLocation(r);
        node->opInfo = d.kind;
        node->opInfo2 = d.info;
    }
}

static void readHeapOperands(Reader *r, DFGNode *node)
{
    if (DFGNode_hasStructureSet(node)) {
        StructureSet *set = ALLOCATE(r, StructureSet);
        needItem(r, "");
        *set = readStructureSet(r);
        node->opInfo = bitsOf(set);
    }
    if (DFGNode_hasStructure(node)) {
        needItem(r, "");
        node->opInfo = bitsOf(readPointer(r));
    }
    if (DFGNode_hasTransition(node)) {
        DFGTransition *t = ALLOCATE(r, DFGTransition);
        needItem(r, "");
        t->previous = readPointer(r);
        need(r, " -> ");
        t->next = readPointer(r);
        node->opInfo = bitsOf(t);
    }
    if (DFGNode_hasCellOperand(node)) {
        needItem(r, "");
        JSValue v = eat(r, "invalid cell operand: ") ? readValue(r) : (JSValue)(uintptr_t)readPointer(r);
        node->opInfo = v == ValueEmpty ? 0 : bitsOf(freeze(r, v, NULL, false, !JSValue_isCell(v)));
    }
}

static void readAccessData(Reader *r, DFGNode *node)
{
    Arena *arena = r->g->arena;
    if (DFGNode_hasStorageAccessData(node)) {
        DFGStorageAccessData *data = ALLOCATE(r, DFGStorageAccessData);
        needItem(r, "id");
        data->identifierNumber = readUnsigned(r);
        need(r, ", ");
        data->offset = readSigned(r);
        node->opInfo = bitsOf(data);
    }
    if (node->op == DFG_MultiGetByOffset) {
        DFGMultiGetByOffsetData *data = ALLOCATE(r, DFGMultiGetByOffsetData);
        needItem(r, "id");
        data->identifierNumber = readUnsigned(r);
        while (isNext(r, ", [")) {
            need(r, ", ");
            DFGMultiGetByOffsetCase c = { .set = readStructureSet(r) };
            need(r, ":");
            c.method = readMethod(r);
            Vector_append(arena, &data->cases, c);
        }
        node->opInfo = bitsOf(data);
    }
    if (node->op == DFG_MultiPutByOffset || node->op == DFG_MultiDeleteByOffset) {
        DFGMultiPutByOffsetData *data = ALLOCATE(r, DFGMultiPutByOffsetData);
        _Static_assert(sizeof(DFGMultiPutByOffsetData) == sizeof(DFGMultiDeleteByOffsetData) && offsetof(DFGMultiPutByOffsetData, cases) == offsetof(DFGMultiDeleteByOffsetData, cases), "one layout");
        needItem(r, "id");
        data->identifierNumber = readUnsigned(r);
        while (isNext(r, ", <Transition") || isNext(r, ", <Replace")) {
            need(r, ", ");
            Vector_append(arena, &data->cases, readPutCase(r));
        }
        node->opInfo = bitsOf(data);
    }
    if (node->op == DFG_MatchStructure) {
        DFGMatchStructureData *data = ALLOCATE(r, DFGMatchStructureData);
        while (eatItem(r, "0x")) {
            __typeof__(*data->variants.data) variant = { .structure = (Structure *)(uintptr_t)readNumber(r, 16) };
            need(r, "=>");
            variant.result = eat(r, "true");
            if (!variant.result)
                need(r, "false");
            Vector_append(arena, &data->variants, variant);
        }
        node->opInfo = bitsOf(data);
    }
    if (DFGNode_hasVariableAccessData(node, r->g) && (eatItem(r, "loc") || eatItem(r, "arg") || eatItem(r, "tmp") || eatItem(r, "this"))) {
        while (r->p[-1] != ' ' && r->p[-1] != '(')
            r->p--;
        node->opInfo = bitsOf(readVariable(r));
    }
    if (DFGNode_hasStackAccessData(node)) {
        DFGStackAccessData *data = ALLOCATE(r, DFGStackAccessData);
        needItem(r, "");
        data->operand = readOperand(r);
        data->machineLocal = eat(r, ", machine:") ? readVirtualRegister(r) : InvalidVirtualRegister;
        need(r, ", ");
        data->format = (uint8_t)readFlushFormat(r);
        node->opInfo = bitsOf(data);
        Vector_append(arena, &r->g->stackAccessData, data);
    }
    if (DFGNode_hasUnlinkedOperand(node)) {
        needItem(r, "");
        node->opInfo = DFGOperand_asBits(readOperand(r));
    }
}

static void readBirth(Reader *r, DFGNode *node)
{
    uint32_t vectorLengthHint = 0;
    if (DFGNode_hasVectorLengthHint(node)) {
        needItem(r, "vectorLengthHint = ");
        node->opInfo2 = vectorLengthHint = readUnsigned(r);
    }
    if (node->op == DFG_LazyJSConstant) {
        DFGLazyJSValue *v = ALLOCATE(r, DFGLazyJSValue);
        needItem(r, "");
        *v = readLazyJSValue(r);
        node->opInfo = bitsOf(v);
    }
    if (DFGNode_hasIndexingType(node)) {
        needItem(r, "IndexingType:0x");
        uint8_t mode = (uint8_t)readNumber(r, 16);
        if (node->op == DFG_NewArrayBuffer || node->op == DFG_PhantomNewArrayBuffer)
            node->opInfo2 = (DFGNewArrayBufferData){ { .vectorLengthHint = vectorLengthHint, .indexingMode = mode } }.asQuadWord;
        else if (node->op == DFG_NewArrayWithSpecies) {
            node->opInfo = (DFGNewArrayWithSpeciesData){ { .arrayMode = DFGNode_arrayMode(node).word, .indexingMode = mode, .vectorLengthHint = (uint8_t)vectorLengthHint } }.asQuadWord;
            node->opInfo2 = 0;
        } else
            node->opInfo = mode;
    }
    if (node->op == DFG_Upsilon) {
        needItem(r, "^");
        uint32_t phi = readUnsigned(r);
        if (phi < r->g->nodes.size && r->g->nodes.data[phi])
            node->opInfo = bitsOf(r->g->nodes.data[phi]);
        else
            fail(r, "the number of a phi");
    }
    if (node->op == DFG_NotifyWrite || node->op == DFG_ConstantStoragePointer) {
        needItem(r, "");
        node->opInfo = bitsOf(readPointer(r));
    }
    if (DFGNode_hasObjectMaterializationData(node)) {
        DFGObjectMaterializationData *data = ALLOCATE(r, DFGObjectMaterializationData);
        needItem(r, "[");
        while (!r->failed && !eat(r, "]")) {
            if (data->properties.size)
                need(r, ", ");
            Vector_append(r->g->arena, &data->properties, readPromotedLocation(r));
        }
        node->opInfo2 = bitsOf(data);
    }
}

static void readVarargsAndConstants(Reader *r, DFGNode *node)
{
    if (DFGNode_hasCallVarargsData(node)) {
        DFGCallVarargsData *data = ALLOCATE(r, DFGCallVarargsData);
        needItem(r, "firstVarArgOffset = ");
        data->firstVarArgOffset = readSigned(r);
        node->opInfo = bitsOf(data);
    }
    if (DFGNode_hasLoadVarargsData(node)) {
        DFGLoadVarargsData *data = ALLOCATE(r, DFGLoadVarargsData);
        needItem(r, "start = ");
        data->start = readVirtualRegister(r);
        needItem(r, "count = ");
        data->count = readVirtualRegister(r);
        data->machineStart = eatItem(r, "machineStart = ") ? readVirtualRegister(r) : InvalidVirtualRegister;
        data->machineCount = eatItem(r, "machineCount = ") ? readVirtualRegister(r) : InvalidVirtualRegister;
        needItem(r, "offset = ");
        data->offset = readUnsigned(r);
        needItem(r, "mandatoryMinimum = ");
        data->mandatoryMinimum = readUnsigned(r);
        needItem(r, "limit = ");
        data->limit = readUnsigned(r);
        node->opInfo = bitsOf(data);
    }
    if (node->op == DFG_GetInternalField || node->op == DFG_PutInternalField) {
        needItem(r, "internalFieldIndex = ");
        node->opInfo = readUnsigned(r);
    }
    if (DFGNode_hasIntrinsic(node)) {
        needItem(r, "intrinsic = ");
        node->opInfo = readUnsigned(r);
    }
    if (DFGNode_isConstant(node)) {
        needItem(r, "");
        node->opInfo = bitsOf(readFrozenValue(r, false));
    }
    if (node->op == DFG_EnumeratorNextUpdateIndexAndMode || node->op == DFG_EnumeratorNextUpdatePropertyName || node->op == DFG_EnumeratorHasOwnProperty || node->op == DFG_EnumeratorInByVal) {
        needItem(r, "enumeratorModes = ");
        node->opInfo2 = readUnsigned(r);
    }
    if (node->op == DFG_ExtractFromTuple) {
        needItem(r, "<<");
        node->opInfo = readUnsigned(r);
    }
}

static void readTargets(Reader *r, DFGNode *node)
{
    Arena *arena = r->g->arena;
    static const char *const kinds[] = { [DFG_SwitchImm] = "SwitchImm", [DFG_SwitchChar] = "SwitchChar", [DFG_SwitchString] = "SwitchString", [DFG_SwitchCell] = "SwitchCell" };
    if (node->op == DFG_Jump) {
        needItem(r, "T:");
        node->opInfo = bitsOf(blockOf(r));
    }
    if (node->op == DFG_Branch) {
        DFGBranchData *data = ALLOCATE(r, DFGBranchData);
        needItem(r, "T:");
        data->taken = readBranchTarget(r);
        needItem(r, "F:");
        data->notTaken = readBranchTarget(r);
        node->opInfo = bitsOf(data);
    }
    if (node->op == DFG_Switch) {
        DFGSwitchData *data = ALLOCATE(r, DFGSwitchData);
        needItem(r, "");
        data->kind = (uint8_t)READ_NAME(r, kinds);
        while (!r->failed && !eatItem(r, "default:")) {
            needItem(r, "");
            DFGSwitchCase c = { .value = readLazyJSValue(r) };
            need(r, ":");
            c.target = readBranchTarget(r);
            Vector_append(arena, &data->cases, c);
        }
        data->fallThrough = readBranchTarget(r);
        node->opInfo = bitsOf(data);
    }
    if (node->op == DFG_EntrySwitch) {
        DFGEntrySwitchData *data = ALLOCATE(r, DFGEntrySwitchData);
        while (eatItem(r, "#")) {
            r->p--;
            Vector_append(arena, &data->cases, blockOf(r));
        }
        node->opInfo = bitsOf(data);
    }
}

/// Jumps over what clobberize and mayExit say.
static void readOrigin(Reader *r, DFGNode *node)
{
    const CodeOrigin unset = { NULL, invalidBytecodeIndex };
    const char *end = r->p + strcspn(r->p, "\n");
    while (r->p < end && !eatItem(r, "bc#") && !eatItem(r, "ExitValid") && !eatItem(r, "ExitInvalid"))
        r->p++, r->isFirstItem = false;
    if (r->p >= end) {
        fail(r, "the origin of a node");
        return;
    }
    while (r->p[-1] != ' ' && r->p[-1] != '(')
        r->p--;
    node->origin.semantic = node->origin.forExit = unset;
    if (isNext(r, "bc#")) {
        r->at.bytecodeIndex = readBytecodeIndex(r);
        r->hasOrigin = true;
        node->origin.semantic = node->origin.forExit = r->at;
        if (eat(r, ", exit: "))
            node->origin.forExit = readCodeOrigin(r);
        need(r, ", ");
    }
    node->origin.exitOK = eat(r, "ExitValid");
    if (!node->origin.exitOK)
        need(r, "ExitInvalid");
    node->origin.wasHoisted = eat(r, ", WasHoisted");
}

static void readNode(Reader *r, DFGBasicBlock *block)
{
    DFGGraph *g = r->g;
    DFGNode *node = nodeOf(r);
    if (!node)
        return;
    need(r, ":<");
    bool mustGenerate = eat(r, "!");
    if (!mustGenerate)
        need(r, " ");
    node->refCount = readUnsigned(r) + mustGenerate;
    need(r, ":");
    if (!eat(r, "-"))
        node->virtualRegister = readVirtualRegister(r);
    need(r, ">\t");
    need(r, DFG_nodeNames[node->op]);
    need(r, "(");
    r->isFirstItem = true;
    uint32_t first = g->varArgChildren.size, count = 0;
    DFGEdge edges[3] = { DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE }, edge = DFG_NO_EDGE;
    for (; readEdge(r, &edge); count++) {
        Vector_append(g->arena, &g->varArgChildren, edge);
        if (count < 3)
            edges[count] = edge;
    }
    node->flags = readFlags(r);
    if (node->flags & NodeHasVarArgs)
        node->children = (DFGAdjacencyList){ .list = { first, count } };
    else {
        node->children = (DFGAdjacencyList){ { edges[0], edges[1], edges[2] } };
        g->varArgChildren.size = first;
        if (count > 3)
            fail(r, "at most three children");
    }
    readPrediction(r, node);
    readNumbers(r, node);
    readNames(r, node);
    readHeapOperands(r, node);
    readAccessData(r, node);
    readBirth(r, node);
    readVarargsAndConstants(r, node);
    readTargets(r, node);
    readOrigin(r, node);
    need(r, ")");
    if (eat(r, "  predicting ")) {
        SpeculatedType prediction = readSpeculation(r, "\n");
        if (DFGNode_hasHeapPrediction(node))
            node->opInfo2 = prediction;
    }
    need(r, "\n");
    Vector_append(g->arena, &block->nodes, node);
}

static void readPhis(Reader *r, DFGBasicBlock *block)
{
    DFGGraph *g = r->g;
    while (!r->failed && !eat(r, "\n")) {
        need(r, " ");
        DFGNode *phi = nodeOf(r);
        if (!phi)
            return;
        need(r, "<");
        DFGOperand operand = { DFG_OPERAND_ARGUMENT, 0 };
        bool hasOperand = !isNext(r, ",");
        if (hasOperand)
            operand = readOperand(r);
        need(r, ",");
        phi->refCount = readUnsigned(r);
        phi->flags = 0;
        if (isNext(r, ", ")) {
            const char *end = r->p + strcspn(r->p, ">");
            r->isFirstItem = false;
            char item[512];
            snprintf(item, sizeof item, "%.*s)", (int)(end - r->p), r->p);
            Reader inside = *r;
            inside.p = item;
            phi->flags = readFlags(&inside);
            r->p = end;
        }
        need(r, ">->(");
        phi->children = (DFGAdjacencyList){ { DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE } };
        for (uint32_t c = 0; c < 3 && !isNext(r, ")"); c++) {
            if (c)
                need(r, ", ");
            phi->children.child[c] = DFGEdge_make(nodeOf(r), UntypedUse);
        }
        need(r, ")");
        eat(r, ",");
        Vector_append(g->arena, &block->phis, phi);
        if (hasOperand)
            phi->opInfo2 = DFGOperand_asBits(operand) + 1;
    }
}

/// readPhis() leaves the operand in opInfo2 until all nodes have their variables.
static void giveVariablesToPhis(Reader *r)
{
    DFGGraph *g = r->g;
    Vector_for(&g->blocks, b) {
        const DFGBasicBlock *block = g->blocks.data[b];
        for (uint32_t i = 0; block && i < block->phis.size; i++) {
            DFGNode *phi = block->phis.data[i];
            if (!phi->opInfo2)
                continue;
            DFGOperand operand = DFGOperand_fromBits(phi->opInfo2 - 1);
            phi->opInfo2 = 0;
            const DFGNode *child = phi->children.child[0].word ? DFGEdge_node(phi->children.child[0]) : NULL;
            DFGVariableAccessData *v = child && DFGNode_hasVariableAccessData(child, g) ? DFGNode_variableAccessData(child) : NULL;
            if (!v || DFGOperand_asBits(v->operand) != DFGOperand_asBits(operand))
                v = DFGGraph_addVariableAccessData(g, operand);
            phi->opInfo = bitsOf(v);
        }
    }
}

static bool operandInRange(DFGOperandCounts counts, DFGOperand o)
{
    if (o.value < 0)
        return false;
    uint32_t value = (uint32_t)o.value;
    if (o.kind == DFG_OPERAND_ARGUMENT)
        return value < counts.arguments;
    if (o.kind == DFG_OPERAND_LOCAL)
        return value < counts.locals;
    return o.kind == DFG_OPERAND_TMP && value < counts.tmps;
}

static void readVarLinks(Reader *r, DFGNode **variables)
{
    while (!r->failed && !eat(r, "\n")) {
        eat(r, " ");
        DFGOperand o = readOperand(r);
        need(r, ":");
        DFGNode *node = nodeOf(r);
        if (r->failed)
            return;
        if (!operandInRange(r->g->operands, o)) {
            fail(r, "an operand in range");
            return;
        }
        variables[DFGOperandCounts_operandIndex(r->g->operands, o)] = node;
    }
}

static void readLive(Reader *r, DFGBasicBlock *block, bool isHead)
{
    while (!r->failed && !eat(r, "\n")) {
        eat(r, ", ");
        bool isShadow = eat(r, "shadow(");
        DFGNodeFlowProjection p = { (uintptr_t)nodeOf(r) | isShadow };
        if (isShadow)
            need(r, ")");
        if (isHead)
            Vector_append(r->g->arena, &block->ssa->liveAtHead, p);
        else
            Vector_append(r->g->arena, &block->ssa->liveAtTail, p);
    }
}

static uint8_t readClobberState(Reader *r)
{
    static const char *const names[] = { [DFG_StructuresAreWatched] = "StructuresAreWatched", [DFG_StructuresAreClobbered] = "StructuresAreClobbered" };
    return (uint8_t)READ_NAME(r, names);
}

static bool eatAnalysis(Reader *r)
{
    const struct { const char *title; bool *saw; } titles[] = {
        { "  Dominated by: ", &r->sawDominators }, { "  Dominates: ", &r->sawDominators }, { "  Dominance Frontier: ", &r->sawDominators }, { "  Iterated Dominance Frontier: ", &r->sawDominators },
        { "  Backwards dominates by: ", &r->sawBackwards }, { "  Backwards dominates: ", &r->sawBackwards }, { "  Control equivalent to:", &r->sawEquivalence }, { "  Loop header, contains:", &r->sawLoops },
        { "  Containing loop headers:", &r->sawLoops }
    };
    for (uint32_t i = 0; i < sizeof titles / sizeof *titles; i++) {
        if (!eat(r, titles[i].title))
            continue;
        *titles[i].saw = true;
        nextLine(r);
        return true;
    }
    return false;
}

typedef struct SuccessorList {
    bool hasTerminal;
    Vector(DFGBasicBlock *) blocks;
} SuccessorList;

static void readBlockHead(Reader *r, DFGBasicBlock *block, SuccessorList *successors)
{
    need(r, " (");
    if (!isNext(r, ")")) {
        CodeOrigin first = readCodeOrigin(r);
        if (!r->hasOrigin)
            r->at.inlineCallFrame = first.inlineCallFrame;
        const InlineCallFrame *f = first.inlineCallFrame;
        BytecodeIndex begin = first.bytecodeIndex;
        for (; f; f = f->directCaller.inlineCallFrame)
            begin = f->directCaller.bytecodeIndex;
        block->bytecodeBegin = begin;
    }
    need(r, "):");
    block->isReachable = !eat(r, " (skipped)");
    block->isOSRTarget = eat(r, " (OSR target)");
    block->isCatchEntrypoint = eat(r, " (Catch Entrypoint)");
    need(r, "\n");
    if (eat(r, "  Execution count: ")) {
        block->executionCount = readFloat(r);
        need(r, "\n");
    }
    need(r, "  Predecessors:");
    while (!r->failed && eat(r, " "))
        Vector_append(r->g->arena, &block->predecessors, blockOf(r));
    need(r, "\n");
    need(r, "  Successors:");
    if (eat(r, " <invalid>")) {
        successors->hasTerminal = false;
        need(r, "\n");
    } else {
        successors->hasTerminal = true;
        while (!r->failed && eat(r, " "))
            Vector_append(r->g->arena, &successors->blocks, blockOf(r));
        need(r, "\n");
    }
    while (eatAnalysis(r))
        ;
    if (eat(r, "  Phi Nodes:"))
        readPhis(r, block);
}

static void skipLine(Reader *r, const char *title)
{
    need(r, title);
    nextLine(r);
}

static void checkSuccessors(Reader *r, DFGBasicBlock *block, const SuccessorList *expected)
{
    if (r->failed)
        return;
    bool actualHasTerminal = DFGBasicBlock_terminal(block, NULL) != NULL;
    if (actualHasTerminal != expected->hasTerminal) {
        fail(r, "successors matching the block terminal");
        return;
    }
    if (!actualHasTerminal)
        return;
    uint32_t count = DFGBasicBlock_numSuccessors(block);
    if (count != expected->blocks.size) {
        fail(r, "successors matching the block terminal");
        return;
    }
    for (uint32_t i = 0; i < count; i++) {
        if (*DFGBasicBlock_successor(block, i) != expected->blocks.data[i]) {
            fail(r, "successors matching the block terminal");
            return;
        }
    }
}

static void readBlock(Reader *r)
{
    static const char *const directions[] = { "InvalidBranchDirection", "TakeTrue", "TakeFalse", "TakeBoth" };
    need(r, "Block ");
    DFGBasicBlock *block = blockOf(r);
    if (!block)
        return;
    bool ssa = r->g->form == DFG_SSA;
    SuccessorList successors = { 0 };
    readBlockHead(r, block, &successors);
    need(r, "  States: ");
    block->cfaStructureClobberStateAtHead = readClobberState(r);
    block->cfaHasVisited = !eat(r, ", CurrentlyCFAUnreachable");
    block->intersectionOfCFAHasVisited = !eat(r, ", CFAUnreachable");
    need(r, "\n");
    if (ssa) {
        need(r, "  Live: ");
        readLive(r, block, true);
    } else {
        skipLine(r, "  Vars Before: ");
        skipLine(r, "  Intersected Vars Before: ");
        need(r, "  Var Links: ");
        readVarLinks(r, block->variablesAtHead);
    }
    while (!r->failed && !eat(r, "  States: ")) {
        r->p += strspn(r->p, " ");
        if (eat(r, "--> "))
            readFrame(r);
        else if (eat(r, "<-- ")) {
            if (r->at.inlineCallFrame)
                r->at.inlineCallFrame = r->at.inlineCallFrame->directCaller.inlineCallFrame;
            nextLine(r);
        } else
            readNode(r, block);
    }
    checkSuccessors(r, block, &successors);
    block->cfaBranchDirection = (uint8_t)READ_NAME(r, directions);
    need(r, ", ");
    block->cfaStructureClobberStateAtTail = readClobberState(r);
    block->cfaDidFinish = !eat(r, ", CFAInvalidated");
    need(r, "\n");
    if (ssa) {
        need(r, "  Live: ");
        readLive(r, block, false);
    } else {
        skipLine(r, "  Vars After: ");
        need(r, "  Var Links: ");
        readVarLinks(r, block->variablesAtTail);
    }
    need(r, "\n");
}

static uint32_t opOfName(Reader *r)
{
    size_t length = strcspn(r->p, "(");
    for (uint32_t op = 0; op < DFG_NODE_TYPE_COUNT; op++) {
        if (strlen(DFG_nodeNames[op]) == length && !memcmp(DFG_nodeNames[op], r->p, length))
            return op;
    }
    fail(r, "the name of a node");
    return 0;
}

static void makeNode(Reader *r, uint32_t index, uint32_t op)
{
    if (r->failed)
        return;
    if (index == UINT32_MAX) {
        fail(r, "a node number in range");
        return;
    }
    DFGGraph *g = r->g;
    if (g->nodes.size <= index)
        Vector_resize(g->arena, &g->nodes, index + 1);
    if (g->nodes.data[index]) {
        fail(r, "a number that no other node has");
        return;
    }
    Vector_append(g->arena, &g->freeNodeIndices, index);
    DFGGraph_addNode(g, (DFGNodeType)op, (DFGNodeOrigin){ { NULL, invalidBytecodeIndex }, { NULL, invalidBytecodeIndex }, false, false }, 0, 0, DFG_NO_EDGE, DFG_NO_EDGE, DFG_NO_EDGE);
}

static bool endsWith(const char *line, const char *at, const char *what)
{
    size_t length = strlen(what);
    return (size_t)(at - line) >= length && !memcmp(at - length, what, length);
}

/// Registers of the machine do not count: they stand behind a colon, or in the places of LoadVarargs that say so.
static void countOperands(DFGGraph *g, const char *line, const char *end)
{
    static const char *const names[] = { [DFG_OPERAND_ARGUMENT] = "arg", [DFG_OPERAND_LOCAL] = "loc", [DFG_OPERAND_TMP] = "tmp" };
    uint32_t *const counts[] = { [DFG_OPERAND_ARGUMENT] = &g->operands.arguments, [DFG_OPERAND_LOCAL] = &g->operands.locals, [DFG_OPERAND_TMP] = &g->operands.tmps };
    for (const char *c = line + 1; c + 3 < end; c++) {
        for (uint32_t kind = 0; kind < 3; kind++) {
            if (memcmp(c, names[kind], 3) || c[3] < '0' || c[3] > '9' || !strchr(" (<", c[-1]) || endsWith(line, c, "machineStart = ") || endsWith(line, c, "machineCount = "))
                continue;
            errno = 0;
            unsigned long parsed = strtoul(c + 3, NULL, 10);
            if (errno == ERANGE || parsed >= UINT32_MAX)
                continue;
            uint32_t count = (uint32_t)parsed + 1;
            if (*counts[kind] < count)
                *counts[kind] = count;
        }
    }
}

/// First walk: every node and block gets its place, so that the second can point at them.
static void makeNodesAndBlocks(Reader *r)
{
    DFGGraph *g = r->g;
    Vector(uint32_t) blocks = { 0 };
    for (; *r->p && !r->failed; nextLine(r)) {
        const char *line = r->p, *end = line + strcspn(line, "\n");
        if (eat(r, "Block #")) {
            uint32_t index = readUnsigned(r);
            if (r->failed)
                continue;
            if (index == UINT32_MAX) {
                fail(r, "a block number in range");
                continue;
            }
            Vector_for(&blocks, i) {
                if (blocks.data[i] == index) {
                    fail(r, "a number that no other block has");
                    break;
                }
            }
            if (!r->failed)
                Vector_append(g->arena, &blocks, index);
            continue;
        }
        r->p += strspn(r->p, " ");
        if (isNext(r, "--> ") || isNext(r, "<-- "))
            continue;
        countOperands(g, line, end);
        if (eat(r, "Phi Nodes:")) {
            while (r->p < end) {
                if (eat(r, " D@") && r->p + strspn(r->p, "0123456789") < end && r->p[strspn(r->p, "0123456789")] == '<')
                    makeNode(r, readUnsigned(r), DFG_Phi);
                else if (!r->failed)
                    r->p++;
                else
                    break;
            }
            continue;
        }
        if (!eat(r, "D@"))
            continue;
        uint32_t index = readUnsigned(r);
        r->p += strcspn(r->p, "\t\n");
        need(r, "\t");
        makeNode(r, index, opOfName(r));
    }
    if (r->failed)
        return;
    uint64_t totalOperands = (uint64_t)g->operands.arguments + (uint64_t)g->operands.locals + (uint64_t)g->operands.tmps;
    if (totalOperands > UINT32_MAX / sizeof(DFGAbstractValue)) {
        fail(r, "operand counts in range");
        return;
    }
    Vector_for(&blocks, i) {
        uint32_t index = blocks.data[i];
        if (g->blocks.size <= index)
            Vector_resize(g->arena, &g->blocks, index + 1);
        DFGBasicBlock *block = DFGBasicBlock_new(g, invalidBytecodeIndex, NAN);
        block->index = index;
        g->blocks.data[index] = block;
    }
}

static void readGraphHead(Reader *r)
{
    static const char *const fixpoint[] = { "BeforeFixpoint", "FixpointNotConverged", "FixpointConverged" };
    static const char *const forms[] = { "LoadStore", "ThreadedCPS", "SSA" };
    static const char *const unified[] = { "LocallyUnified", "GloballyUnified" }, *const counted[] = { "EverythingIsLive", "ExactRefCount" };
    DFGGraph *g = r->g;
    need(r, "\nDFG for ");
    nextLine(r);
    need(r, "  Fixpoint state: ");
    g->fixpointState = (uint8_t)READ_NAME(r, fixpoint);
    need(r, "; Form: ");
    g->form = (uint8_t)READ_NAME(r, forms);
    need(r, "; Unification state: ");
    g->unificationState = (uint8_t)READ_NAME(r, unified);
    need(r, "; Ref count state: ");
    g->refCountState = (uint8_t)READ_NAME(r, counted);
    need(r, "\n");
}

static void readArguments(Reader *r)
{
    DFGGraph *g = r->g;
    while (eat(r, "  Argument formats for entrypoint index: ")) {
        readUnsigned(r);
        need(r, " : ");
        Vector(DFGFlushFormat) formats = { 0 };
        while (!r->failed && !eat(r, "\n")) {
            eat(r, ", ");
            Vector_append(g->arena, &formats, readFlushFormat(r));
        }
        if (formats.size != g->operands.arguments)
            fail(r, "as many formats as arguments");
        else
            Vector_append(g->arena, &g->argumentFormats, formats.data);
    }
    while (eat(r, "  Arguments for block")) {
        DFGBasicBlock *root = blockOf(r);
        need(r, ": ");
        Vector(DFGNode *) arguments = { 0 };
        while (!r->failed && !eat(r, "\n")) {
            eat(r, ", ");
            Vector_append(g->arena, &arguments, nodeOf(r));
        }
        if (arguments.size != g->operands.arguments)
            fail(r, "as many arguments as declared");
        else
            Vector_append(g->arena, &g->rootToArguments, (__typeof__(*g->rootToArguments.data)){ root, arguments.data });
    }
    need(r, "\n");
}

/// Both kinds of line in front of the blocks say how many arguments there are.
static void countArguments(Reader *r)
{
    const char *before = r->p;
    uint32_t count = 1;
    const char *end = r->p + strcspn(r->p, "\n");
    const char *payload = NULL;
    if (eat(r, "  Argument formats for entrypoint index: ")) {
        const char *sep = strstr(r->p, " : ");
        if (sep && sep < end)
            payload = sep + 3;
    } else if (eat(r, "  Arguments for block")) {
        const char *sep = strstr(r->p, ": ");
        if (sep && sep < end)
            payload = sep + 2;
    }
    if (payload) {
        if (payload >= end)
            count = 0;
        else {
            for (const char *p = payload; p < end; p++)
                count += *p == ',';
        }
    }
    r->g->operands.arguments = count;
    r->p = before;
}

static void readListedValues(Reader *r)
{
    const char *list = strstr(r->p, "\nGC Values:\n");
    if (!list) {
        fail(r, "\"GC Values:\" at the end");
        return;
    }
    r->p = list + strlen("\nGC Values:\n");
    while (eat(r, "    ")) {
        readFrozenValue(r, true);
        need(r, "\n");
    }
    if (*r->p)
        fail(r, "the end of the text");
}

DFGGraph *DFG_readGraph(Arena *arena, const char *text, char *message, size_t room)
{
    DFGGraph *g = Arena_allocate(arena, sizeof *g);
    DFGGraph_init(g, arena);
    Reader r = { .g = g, .text = text, .p = text, .message = message, .room = room };
    readGraphHead(&r);
    const char *body = r.p;
    countArguments(&r);
    makeNodesAndBlocks(&r);
    if (r.failed)
        return NULL;
    r.p = body;
    readListedValues(&r);
    if (!r.failed)
        r.p = body;
    readArguments(&r);
    while (isNext(&r, "Block "))
        readBlock(&r);
    need(&r, "GC Values:\n");
    if (r.failed)
        return NULL;
    giveVariablesToPhis(&r);
    Vector_for(&g->blocks, b) {
        DFGBasicBlock *block = g->blocks.data[b];
        if (block && (!b || block->isCatchEntrypoint))
            Vector_append(arena, &g->roots, block);
    }
    for (uint32_t i = g->nodes.size; i--;) {
        if (!g->nodes.data[i])
            Vector_append(arena, &g->freeNodeIndices, i);
    }
    if (r.sawDominators)
        g->form == DFG_SSA ? DFGGraph_ensureSSADominators(g) : DFGGraph_ensureCPSDominators(g);
    if (r.sawLoops)
        g->form == DFG_SSA ? DFGGraph_ensureSSANaturalLoops(g) : DFGGraph_ensureCPSNaturalLoops(g);
    if (r.sawEquivalence)
        DFGGraph_ensureControlEquivalenceAnalysis(g);
    if (r.sawBackwards)
        DFGGraph_ensureBackwardsDominators(g);
    return g;
}
