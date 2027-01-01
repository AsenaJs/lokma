/// After dfg/DFGClobberize.h, DFGClobberize.cpp, DFGClobbersExitState.cpp, DFGPreciseLocalClobberize.h, DFGAbstractHeap.h and DFGClobberSet.cpp of JavaScriptCore (two-clause BSD):
/// what each node reads, writes and defines.
///
/// To read World and to write Heap is to run anything at all. A node that writes something, if only SideState, is never moved. What cannot change is not named as read. An exit reads
/// everything, and no node says so. What the rules here differ in from JavaScriptCore's stands in the hand-over of the effects with its reason; `tests/jsc/dfg_rules.py` compares.
#include "DFGEffects.h"
#include "executable.h"
#include "options.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static _Noreturn void stopAt(const DFGNode *node, const char *what)
{
    fprintf(stderr, "DFGClobberize: D@%u %s: %s\n", node->index, node->op < DFG_NODE_TYPE_COUNT ? DFG_nodeNames[node->op] : "?", what);
    abort();
}

static DFGAbstractHeapKind superKind(DFGAbstractHeapKind kind)
{
    switch (kind) {
    case AbstractHeap_InvalidAbstractHeap: case AbstractHeap_World: case DFG_ABSTRACT_HEAP_COUNT:
        return AbstractHeap_InvalidAbstractHeap;
    case AbstractHeap_Heap: case AbstractHeap_Stack: case AbstractHeap_SideState:
        return AbstractHeap_World;
    case AbstractHeap_IndexedInt32Properties: case AbstractHeap_IndexedDoubleProperties: case AbstractHeap_IndexedContiguousProperties: case AbstractHeap_IndexedArrayStorageProperties:
    case AbstractHeap_DirectArgumentsProperties: case AbstractHeap_ScopeProperties: case AbstractHeap_TypedArrayProperties:
        return AbstractHeap_IndexedProperties;
    case AbstractHeap_IndexedProperties: case AbstractHeap_NamedProperties: case AbstractHeap_Butterfly_publicLength: case AbstractHeap_Butterfly_vectorLength:
    case AbstractHeap_GetterSetter_getter: case AbstractHeap_GetterSetter_setter: case AbstractHeap_JSCell_cellState: case AbstractHeap_JSCell_indexingType:
    case AbstractHeap_JSCell_structureID: case AbstractHeap_JSCell_typeInfoFlags: case AbstractHeap_JSObject_butterfly: case AbstractHeap_JSPropertyNameEnumerator_cachedPropertyNames:
    case AbstractHeap_RegExpObject_lastIndex: case AbstractHeap_HeapObjectCount: case AbstractHeap_RegExpState: case AbstractHeap_MathDotRandomState: case AbstractHeap_WallClock:
    case AbstractHeap_JSDateFields: case AbstractHeap_JSMapFields: case AbstractHeap_JSSetFields: case AbstractHeap_JSMapIteratorFields: case AbstractHeap_JSSetIteratorFields:
    case AbstractHeap_JSWeakMapFields: case AbstractHeap_JSWeakSetFields: case AbstractHeap_JSInternalFields: case AbstractHeap_InternalState: case AbstractHeap_CatchLocals:
    case AbstractHeap_Absolute: case AbstractHeap_Watchpoint_fire: case AbstractHeap_MiscFields:
        return AbstractHeap_Heap;
    }
    return AbstractHeap_InvalidAbstractHeap;
}

static DFGAbstractHeap topOf(DFGAbstractHeapKind kind) { return (DFGAbstractHeap){ (uint8_t)kind, true, 0 }; }
static DFGAbstractHeap placeIn(DFGAbstractHeapKind kind, int64_t payload) { return (DFGAbstractHeap){ (uint8_t)kind, false, payload }; }
static uint64_t heapPayload(DFGAbstractHeap h) { return h.isTop ? 0 : (uint64_t)h.payload; }
static bool isSameHeap(DFGAbstractHeap a, DFGAbstractHeap b) { return a.kind == b.kind && a.isTop == b.isTop && (a.isTop || a.payload == b.payload); }
static DFGAbstractHeap supertype(DFGAbstractHeap h) { return h.isTop ? topOf(superKind(h.kind)) : topOf(h.kind); }

bool DFGAbstractHeap_isStrictSubtypeOf(DFGAbstractHeap a, DFGAbstractHeap b)
{
    while (a.kind != AbstractHeap_World && a.kind != AbstractHeap_InvalidAbstractHeap) {
        a = supertype(a);
        if (isSameHeap(a, b))
            return true;
    }
    return false;
}

bool DFGAbstractHeap_overlaps(DFGAbstractHeap a, DFGAbstractHeap b)
{
    return isSameHeap(a, b) || DFGAbstractHeap_isStrictSubtypeOf(a, b) || DFGAbstractHeap_isStrictSubtypeOf(b, a);
}

static DFGEdge sanitized(DFGEdge e) { return DFGEdge_withKillStatus(DFGEdge_withProofStatus(e, false), false); }
static uint64_t mix(uint64_t x)
{
    x *= UINT64_C(0x9e3779b97f4a7c15);
    return x ^ x >> 32;
}

bool DFGPureValue_equal(const DFGPureValue *a, const DFGPureValue *b)
{
    if (!a->graph != !b->graph || a->op != b->op || a->info != b->info)
        return false;
    if (!a->graph)
        return a->children.child[0].word == b->children.child[0].word && a->children.child[1].word == b->children.child[1].word && a->children.child[2].word == b->children.child[2].word;
    if (a->children.list.count != b->children.list.count)
        return false;
    for (uint32_t i = 0; i < a->children.list.count; i++) {
        DFGEdge x = a->graph->varArgChildren.data[a->children.list.first + i], y = b->graph->varArgChildren.data[b->children.list.first + i];
        if (sanitized(x).word != sanitized(y).word)
            return false;
    }
    return true;
}

uint64_t DFGPureValue_hash(const DFGPureValue *v)
{
    uint64_t hash = mix(v->info + v->op);
    uint64_t count = v->graph ? v->children.list.count : 3;
    for (uint64_t i = 0; i < count; i++)
        hash = mix(hash + sanitized(v->graph ? v->graph->varArgChildren.data[v->children.list.first + i] : v->children.child[i]).word);
    return hash;
}

/// A constant is compared by its value and form, not by the node that stands for it.
static bool isSameLazyNode(DFGLazyNode a, DFGLazyNode b)
{
    if (a.constant || b.constant)
        return a.constant == b.constant && a.constantOp == b.constantOp;
    return a.node == b.node;
}

bool DFGHeapLocation_equal(const DFGHeapLocation *a, const DFGHeapLocation *b)
{
    return a->kind == b->kind && isSameHeap(a->heap, b->heap) && a->base == b->base && isSameLazyNode(a->index, b->index) && a->descriptor == b->descriptor && a->extraState == b->extraState;
}

uint64_t DFGHeapLocation_hash(const DFGHeapLocation *l)
{
    uint64_t index = l->index.constant ? (uintptr_t)l->index.constant : (uintptr_t)l->index.node;
    uint64_t hash = mix(heapPayload(l->heap) + ((uint64_t)l->kind << 48 | (uint64_t)l->heap.kind << 40));
    return mix(mix(mix(mix(hash + (uintptr_t)l->base) + index) + (uintptr_t)l->descriptor) + (uintptr_t)l->extraState);
}

/// A set is a table from heap to "named itself": the heaps above a named one are in it with a false.
typedef struct ClobberEntry { DFGAbstractHeap heap; bool isDirect; struct ClobberEntry *next; } ClobberEntry;

static uint64_t heapKey(DFGAbstractHeap h)
{
    return mix(heapPayload(h) ^ (uint64_t)h.kind << 56 ^ (uint64_t)h.isTop << 55) >> 2;
}

static ClobberEntry *findEntry(const DFGClobberSet *s, DFGAbstractHeap h)
{
    uint64_t *slot = HashMap_find(&s->map, heapKey(h));
    for (ClobberEntry *e = slot ? (ClobberEntry *)(uintptr_t)*slot : NULL; e; e = e->next) {
        if (isSameHeap(e->heap, h))
            return e;
    }
    return NULL;
}

static bool addEntry(Arena *a, DFGClobberSet *s, DFGAbstractHeap h, bool isDirect)
{
    ClobberEntry *e = findEntry(s, h);
    if (e) {
        e->isDirect |= isDirect;
        return false;
    }
    e = Arena_allocate(a, sizeof *e);
    *e = (ClobberEntry){ .heap = h, .isDirect = isDirect };
    bool isNew;
    uint64_t *slot = HashMap_add(a, &s->map, heapKey(h), (uint64_t)(uintptr_t)e, &isNew);
    if (!isNew) {
        e->next = (ClobberEntry *)(uintptr_t)*slot;
        *slot = (uint64_t)(uintptr_t)e;
    }
    return true;
}

void DFGClobberSet_add(Arena *a, DFGClobberSet *s, DFGAbstractHeap h)
{
    if (h.kind == AbstractHeap_InvalidAbstractHeap || h.kind >= DFG_ABSTRACT_HEAP_COUNT)
        return;
    ClobberEntry *e = findEntry(s, h);
    if (e && e->isDirect)
        return;
    addEntry(a, s, h, true);
    while (h.kind != AbstractHeap_World) {
        h = supertype(h);
        if (!addEntry(a, s, h, false))
            return;
    }
}

void DFGClobberSet_addAll(Arena *a, DFGClobberSet *s, const DFGClobberSet *other)
{
    if (s == other)
        return;
    for (uint32_t i = 0; i < other->map.size; i++) {
        for (const ClobberEntry *e = (const ClobberEntry *)(uintptr_t)other->map.entries[i].value; e; e = e->next)
            addEntry(a, s, e->heap, e->isDirect);
    }
}

bool DFGClobberSet_overlaps(const DFGClobberSet *s, DFGAbstractHeap h)
{
    if (h.kind == AbstractHeap_InvalidAbstractHeap || h.kind >= DFG_ABSTRACT_HEAP_COUNT)
        return false;
    if (findEntry(s, h))
        return true;
    while (h.kind != AbstractHeap_World) {
        h = supertype(h);
        const ClobberEntry *e = findEntry(s, h);
        if (e && e->isDirect)
            return true;
    }
    return false;
}

/// Operand(VirtualRegister): the head of the frame counts as arguments below 0, `callee` is -2.
static DFGOperand operandOf(VirtualRegister r)
{
    if (VirtualRegister_isLocal(r))
        return (DFGOperand){ DFG_OPERAND_LOCAL, (int32_t)VirtualRegister_toLocal(r) };
    return (DFGOperand){ DFG_OPERAND_ARGUMENT, (int32_t)r - (int32_t)CallFrameSlot_thisArgument };
}
static DFGAbstractHeap stackAt(DFGOperand o) { return placeIn(AbstractHeap_Stack, (int64_t)DFGOperand_asBits(o)); }
static DFGAbstractHeap stackAtRegister(int32_t r) { return stackAt(operandOf((VirtualRegister)r)); }

/// DateField: the parts of a date that a node reads, as payload of JSDateFields.
enum { DateField_LocalBreakdown, DateField_UTCBreakdown, DateField_TimeValue, DateField_Milliseconds };

typedef struct Clobberize { DFGGraph *g; DFGNode *node; const DFGClobberizeVisitor *v; } Clobberize;

static void readHeap(const Clobberize *c, DFGAbstractHeap h) { if (c->v->read) c->v->read(c->v->data, h); }
static void writeHeap(const Clobberize *c, DFGAbstractHeap h) { if (c->v->write) c->v->write(c->v->data, h); }

static void clobberTop(const Clobberize *c)
{
    if (Options.validateDFGClobberize && c->v->clobberTop)
        c->v->clobberTop(c->v->data);
    readHeap(c, topOf(AbstractHeap_World));
    writeHeap(c, topOf(AbstractHeap_Heap));
}

static void defPureOf(const Clobberize *c, DFGNodeType op, DFGAdjacencyList children, uint64_t info)
{
    if (!c->v->defPure)
        return;
    for (int i = 0; i < 3; i++)
        children.child[i] = sanitized(children.child[i]);
    DFGPureValue value = { .op = (uint16_t)op, .children = children, .info = info };
    c->v->defPure(c->v->data, &value);
}

static void defPure(const Clobberize *c, uint64_t info)
{
    if (!DFGNode_hasVarArgs(c->node)) {
        defPureOf(c, c->node->op, c->node->children, info);
        return;
    }
    DFGPureValue value = { .op = c->node->op, .children = c->node->children, .info = info, .graph = c->g };
    if (c->v->defPure)
        c->v->defPure(c->v->data, &value);
}

/// Only the first child counts.
static void defPureOfChild(const Clobberize *c, uint64_t info)
{
    defPureOf(c, c->node->op, (DFGAdjacencyList){ .child = { c->node->children.child[0] } }, info);
}

DFGLazyNode DFGLazyNode_make(DFGNode *node)
{
    if (node && DFGNode_isConstant(node))
        return (DFGLazyNode){ node, DFGNode_constant(node), node->op };
    return (DFGLazyNode){ .node = node };
}
static DFGLazyNode lazyConstant(DFGFrozenValue *value, DFGNodeType op) { return (DFGLazyNode){ NULL, value, op }; }

static void defAt(const Clobberize *c, DFGLocationKind kind, DFGAbstractHeap heap, DFGNode *base, DFGLazyNode index, DFGNode *descriptor, void *extraState, DFGLazyNode value)
{
    if (!c->v->defLocation)
        return;
    DFGHeapLocation at = { (uint8_t)kind, heap, base, index, descriptor, extraState };
    c->v->defLocation(c->v->data, &at, &value);
}
static void defPlace(const Clobberize *c, DFGLocationKind kind, DFGAbstractHeap heap, DFGEdge base, DFGEdge index, DFGNode *value)
{
    defAt(c, kind, heap, DFGEdge_node(base), DFGLazyNode_make(DFGEdge_node(index)), NULL, NULL, DFGLazyNode_make(value));
}
static void defExtra(const Clobberize *c, DFGLocationKind kind, DFGAbstractHeap heap, DFGEdge base, const void *extraState, DFGNode *value)
{
    defAt(c, kind, heap, DFGEdge_node(base), (DFGLazyNode){ 0 }, NULL, (void *)(uintptr_t)extraState, DFGLazyNode_make(value));
}

/// indexedPropertyLocForResultType, indexedPropertyLocToOutOfBoundsSaneChain.
static DFGLocationKind indexedPropertyLoc(const DFGNode *node)
{
    DFGNodeFlags result = node->flags & NodeResultMask;
    if (!result || result == NodeResultJS)
        return DFG_IndexedPropertyJSLoc;
    if (result == NodeResultDouble)
        return DFG_IndexedPropertyDoubleLoc;
    if (result == NodeResultInt52)
        return DFG_IndexedPropertyInt52Loc;
    if (result == NodeResultInt32)
        return DFG_IndexedPropertyInt32Loc;
    stopAt(node, "result of an element");
}
static DFGLocationKind toOutOfBoundsSaneChain(const DFGNode *node, DFGLocationKind kind)
{
    if (kind == DFG_IndexedPropertyInt32Loc)
        return DFG_IndexedPropertyInt32OutOfBoundsSaneChainLoc;
    if (kind == DFG_IndexedPropertyInt52Loc)
        return DFG_IndexedPropertyInt52OutOfBoundsSaneChainLoc;
    if (kind == DFG_IndexedPropertyDoubleLoc)
        return DFG_IndexedPropertyDoubleOutOfBoundsSaneChainLoc;
    if (kind == DFG_IndexedPropertyJSLoc)
        return DFG_IndexedPropertyJSOutOfBoundsSaneChainLoc;
    stopAt(node, "place of an element");
}

static bool isOutOfBoundsSaneChain(DFGArrayMode m) { return m.speculation == Array_OutOfBoundsSaneChain; }
static bool mayStoreToHole(DFGArrayMode m) { return !DFGArrayMode_isInBounds(m); }

static bool hasPhantomSpreadOperand(const Clobberize *c)
{
    for (uint32_t i = 0; i < c->node->children.list.count; i++) {
        DFGNode *child = DFGEdge_node(*DFGGraph_varArgChild(c->g, c->node, i));
        if (child && child->op == DFG_PhantomSpread)
            return true;
    }
    return false;
}

#define READ(kind) readHeap(&c, topOf(AbstractHeap_##kind))
#define WRITE(kind) writeHeap(&c, topOf(AbstractHeap_##kind))
#define READ_AT(kind, payload) readHeap(&c, placeIn(AbstractHeap_##kind, (int64_t)(payload)))
#define WRITE_AT(kind, payload) writeHeap(&c, placeIn(AbstractHeap_##kind, (int64_t)(payload)))
#define TOP(kind) topOf(AbstractHeap_##kind)

/// For the kinds that hold the elements themselves: which heap, and its place.
static DFGAbstractHeapKind elementsHeap(uint8_t type)
{
    return type == Array_Int32 ? AbstractHeap_IndexedInt32Properties : type == Array_Double ? AbstractHeap_IndexedDoubleProperties
        : type == Array_Contiguous ? AbstractHeap_IndexedContiguousProperties : AbstractHeap_IndexedArrayStorageProperties;
}

static void clobberizeEnumeratorOrHasIndexed(Clobberize c, DFGEdge base, DFGEdge index)
{
    READ(JSObject_butterfly);
    DFGArrayMode mode = DFGNode_arrayMode(c.node);
    DFGLocationKind kind = c.node->op == DFG_EnumeratorNextUpdateIndexAndMode ? DFG_EnumeratorNextUpdateIndexAndModeLoc : DFG_HasIndexedPropertyLoc;
    if (mode.type == Array_ForceExit) {
        WRITE(SideState);
        return;
    }
    if (DFGArrayMode_isInBounds(mode) && (mode.type == Array_Int32 || mode.type == Array_Double || mode.type == Array_Contiguous)) {
        DFGAbstractHeap heap = topOf(elementsHeap(mode.type));
        READ(Butterfly_publicLength);
        readHeap(&c, heap);
        defPlace(&c, kind, heap, base, index, c.node);
        return;
    }
    if (DFGArrayMode_isInBounds(mode) && mode.type == Array_ArrayStorage) {
        READ(Butterfly_vectorLength);
        READ(IndexedArrayStorageProperties);
        return;
    }
    clobberTop(&c);
}

static void clobberizeGetByVal(Clobberize c, DFGEdge base, DFGEdge index)
{
    DFGArrayMode mode = DFGNode_arrayMode(c.node);
    DFGLocationKind loc = indexedPropertyLoc(c.node);
    switch ((DFGArrayType)mode.type) {
    case Array_ForceExit:
        WRITE(SideState);
        return;
    case Array_String:
        if (!DFG_isOutOfBounds(mode)) {
            defPure(&c, mode.word);
            return;
        }
        break;
    case Array_DirectArguments:
        if (DFGArrayMode_isInBounds(mode)) {
            READ(DirectArgumentsProperties);
            defPlace(&c, loc, TOP(DirectArgumentsProperties), base, index, c.node);
            return;
        }
        break;
    case Array_ScopedArguments:
        READ(ScopeProperties);
        defPlace(&c, loc, TOP(ScopeProperties), base, index, c.node);
        return;
    case Array_Int32: case Array_Double: case Array_Contiguous:
        if (DFGArrayMode_isInBounds(mode) || isOutOfBoundsSaneChain(mode)) {
            DFGAbstractHeap heap = topOf(elementsHeap(mode.type));
            READ(Butterfly_publicLength);
            readHeap(&c, heap);
            if (mode.type == Array_Int32 && isOutOfBoundsSaneChain(mode))
                loc = DFG_IndexedPropertyInt32OutOfBoundsSaneChainLoc;
            else if (mode.type == Array_Contiguous && isOutOfBoundsSaneChain(mode))
                loc = DFG_IndexedPropertyJSOutOfBoundsSaneChainLoc;
            else if (mode.type == Array_Double && (c.node->flags & NodeResultMask) != NodeResultDouble) {
                if (!isOutOfBoundsSaneChain(mode))
                    stopAt(c.node, "a double as a value needs a sane chain");
                loc = DFG_IndexedPropertyDoubleOrOtherOutOfBoundsSaneChainLoc;
            } else if (mode.type == Array_Double)
                loc = mode.speculation == Array_InBoundsSaneChain ? DFG_IndexedPropertyDoubleSaneChainLoc : isOutOfBoundsSaneChain(mode) ? DFG_IndexedPropertyDoubleOutOfBoundsSaneChainLoc : DFG_IndexedPropertyDoubleLoc;
            defPlace(&c, loc, heap, base, index, c.node);
            return;
        }
        break;
    case Array_Undecided:
        defPure(&c, 0);
        return;
    case Array_ArrayStorage: case Array_SlowPutArrayStorage:
        if (DFGArrayMode_isInBounds(mode)) {
            READ(Butterfly_vectorLength);
            READ(IndexedArrayStorageProperties);
            return;
        }
        break;
    case Array_Int8Array: case Array_Int16Array: case Array_Int32Array: case Array_Uint8Array: case Array_Uint8ClampedArray: case Array_Uint16Array: case Array_Uint32Array:
    case Array_Float16Array: case Array_Float32Array: case Array_Float64Array:
        READ(TypedArrayProperties);
        READ(MiscFields);
        if (mode.mayBeResizable) {
            WRITE(MiscFields);
            WRITE(TypedArrayProperties);
            return;
        }
        defPlace(&c, DFG_isOutOfBounds(mode) ? toOutOfBoundsSaneChain(c.node, loc) : loc, TOP(TypedArrayProperties), base, index, c.node);
        return;
    case Array_AnyTypedArray:
        stopAt(c.node, "impossible array mode for get");
    case Array_SelectUsingPredictions: case Array_Unprofiled: case Array_SelectUsingArguments: case Array_Generic: case Array_BigInt64Array: case Array_BigUint64Array:
        break;
    }
    clobberTop(&c);
}

/// Int32, Double, Contiguous and ArrayStorage in one: they differ in the heap alone.
static void putElement(const Clobberize *c, uint8_t type, DFGArrayMode mode)
{
    readHeap(c, topOf(AbstractHeap_Butterfly_publicLength));
    readHeap(c, topOf(AbstractHeap_Butterfly_vectorLength));
    readHeap(c, topOf(elementsHeap(type)));
    writeHeap(c, topOf(elementsHeap(type)));
    if (mayStoreToHole(mode))
        writeHeap(c, topOf(AbstractHeap_Butterfly_publicLength));
}
static void putTypedElement(Clobberize c, DFGArrayMode mode)
{
    if (mode.mayBeResizable)
        READ(TypedArrayProperties);
    READ(MiscFields);
    WRITE(TypedArrayProperties);
    if (mode.mayBeResizable)
        WRITE(MiscFields);
}

static void clobberizePutByVal(Clobberize c, DFGEdge base, DFGEdge index, DFGNode *value)
{
    DFGArrayMode mode = DFGNode_arrayMode(c.node);
    uint8_t type = DFG_modeForPut(mode).type;
    switch ((DFGArrayType)type) {
    case Array_ForceExit:
        WRITE(SideState);
        return;
    case Array_Int32: case Array_Double: case Array_Contiguous: case Array_ArrayStorage: {
        if (DFG_isOutOfBounds(mode))
            break;
        putElement(&c, type, mode);
        DFGAbstractHeap heap = topOf(elementsHeap(type));
        if (type == Array_Double) {
            defPlace(&c, DFG_IndexedPropertyDoubleLoc, heap, base, index, value);
            defPlace(&c, DFG_IndexedPropertyDoubleSaneChainLoc, heap, base, index, value);
            defPlace(&c, DFG_IndexedPropertyDoubleOutOfBoundsSaneChainLoc, heap, base, index, value);
        } else if (type != Array_ArrayStorage) {
            defPlace(&c, indexedPropertyLoc(c.node), heap, base, index, value);
            defPlace(&c, type == Array_Int32 ? DFG_IndexedPropertyInt32OutOfBoundsSaneChainLoc : DFG_IndexedPropertyJSOutOfBoundsSaneChainLoc, heap, base, index, value);
        }
        return;
    }
    case Array_SlowPutArrayStorage:
        if (mayStoreToHole(mode))
            break;
        putElement(&c, type, mode);
        return;
    case Array_Int8Array: case Array_Int16Array: case Array_Int32Array: case Array_Uint8Array: case Array_Uint8ClampedArray: case Array_Uint16Array: case Array_Uint32Array:
    case Array_Float16Array: case Array_Float32Array: case Array_Float64Array:
        putTypedElement(c, mode);
        return;
    case Array_AnyTypedArray: case Array_String: case Array_DirectArguments: case Array_ScopedArguments:
        stopAt(c.node, "impossible array mode for put");
    case Array_SelectUsingPredictions: case Array_SelectUsingArguments: case Array_Unprofiled: case Array_Undecided: case Array_Generic: case Array_BigInt64Array: case Array_BigUint64Array:
        break;
    }
    clobberTop(&c);
}

static void clobberizeMultiByVal(Clobberize c)
{
    const DFGMultiByValData *data = DFGNode_multiByValData(c.node);
    DFGArrayMode mode = DFGNode_arrayMode(c.node);
    bool isPut = c.node->op == DFG_MultiPutByVal, canUseCSE = true;
    for (uint32_t i = 0; i < 32; i++) {
        ArrayModes one = UINT32_C(1) << i;
        if (!(data->arrayModes & one))
            continue;
        if (one & ALL_TYPED_ARRAY_MODES) {
            if (isPut) {
                putTypedElement(c, mode);
                continue;
            }
            READ(TypedArrayProperties);
            READ(MiscFields);
            if (mode.mayBeResizable) {
                canUseCSE = false;
                WRITE(MiscFields);
                WRITE(TypedArrayProperties);
            }
            continue;
        }
        uint8_t type = one == asArrayModesIgnoringTypedArrays(IsArray | Int32Shape) ? Array_Int32 : one == asArrayModesIgnoringTypedArrays(IsArray | DoubleShape) ? Array_Double : Array_Contiguous;
        if (type == Array_Contiguous && one != asArrayModesIgnoringTypedArrays(IsArray | ContiguousShape))
            stopAt(c.node, "impossible array mode for MultiByVal");
        if (isPut ? DFG_isOutOfBounds(mode) : !(DFGArrayMode_isInBounds(mode) || isOutOfBoundsSaneChain(mode))) {
            clobberTop(&c);
            continue;
        }
        if (isPut) {
            putElement(&c, type, mode);
            continue;
        }
        READ(Butterfly_publicLength);
        readHeap(&c, topOf(elementsHeap(type)));
    }
    if (!isPut && !DFG_isOutOfBounds(mode) && canUseCSE)
        defAt(&c, indexedPropertyLoc(c.node), TOP(IndexedProperties), DFGEdge_node(DFGGraph_children(c.g, c.node, &(uint32_t){ 0 })[0]), DFGLazyNode_make(DFGEdge_node(DFGGraph_children(c.g, c.node, &(uint32_t){ 0 })[1])), NULL,
            (void *)(uintptr_t)data->arrayModes, DFGLazyNode_make(c.node));
}

/// GetTypedArrayByteOffset and its like: one field of a view.
static void clobberizeViewField(Clobberize c, DFGLocationKind kind, bool mayBeResizable, DFGEdge base)
{
    READ(MiscFields);
    if (mayBeResizable)
        WRITE(MiscFields);
    else
        defPlace(&c, kind, TOP(MiscFields), base, DFG_NO_EDGE, c.node);
}

static void defElement(const Clobberize *c, DFGLocationKind kind, DFGAbstractHeap heap, uint32_t index, DFGLazyNode value)
{
    defAt(c, kind, heap, c->node, lazyConstant(DFGGraph_freeze(c->g, JSValue_fromInt32((int32_t)index)), DFG_JSConstant), NULL, NULL, value);
}

static DFGLazyNode newArrayElement(const Clobberize *c, const JSCellButterfly *array, bool isDouble, uint32_t index)
{
    if (!array)
        return DFGLazyNode_make(DFGEdge_node(*DFGGraph_varArgChild(c->g, c->node, index)));
    JSValue v = array->values[index];
    if (isDouble) {
        double d;
        memcpy(&d, &array->values[index], sizeof d);
        v = JSValue_fromDouble(d);
    }
    return lazyConstant(DFGGraph_freeze(c->g, v), isDouble ? DFG_DoubleConstant : DFG_JSConstant);
}

/// NewArray and NewArrayBuffer: the length, and the elements at numbers that the graph has a constant for.
static void clobberizeNewArray(Clobberize c)
{
    const JSCellButterfly *array = c.node->op == DFG_NewArrayBuffer ? (const JSCellButterfly *)JSValue_asCell(DFGNode_cellOperand(c.node)->value) : NULL;
    READ(HeapObjectCount);
    WRITE(HeapObjectCount);
    if (!c.v->defLocation)
        return;
    uint32_t count = array ? array->header.publicLength : (uint32_t)c.node->children.list.count;
    defAt(&c, DFG_ArrayLengthLoc, TOP(Butterfly_publicLength), c.node, (DFGLazyNode){ 0 }, NULL, NULL, lazyConstant(DFGGraph_freeze(c.g, JSValue_fromInt32((int32_t)count)), DFG_JSConstant));
    uint8_t shape = DFGNode_indexingType(c.node) & IndexingShapeMask;
    if (!count || (shape != DoubleShape && shape != Int32Shape && shape != ContiguousShape))
        return;
    DFGAbstractHeap heap = shape == DoubleShape ? TOP(IndexedDoubleProperties) : shape == Int32Shape ? TOP(IndexedInt32Properties) : TOP(IndexedContiguousProperties);
    DFGLocationKind kind = shape == DoubleShape ? DFG_IndexedPropertyDoubleLoc : DFG_IndexedPropertyJSLoc;
    uint32_t used = c.g->uint32ValuesInUse.size;
    if (count < used) {
        for (uint32_t i = 0; i < count; i++)
            defElement(&c, kind, heap, i, newArrayElement(&c, array, shape == DoubleShape, i));
        return;
    }
    for (uint32_t i = 0; i < used; i++) {
        uint32_t index = c.g->uint32ValuesInUse.data[i];
        if (index < count)
            defElement(&c, kind, heap, index, newArrayElement(&c, array, shape == DoubleShape, index));
    }
}

static bool writesStructures(const DFGNode *node)
{
    if (node->op == DFG_MultiPutByOffset) {
        const DFGMultiPutByOffsetData *data = DFGNode_multiPutByOffsetData(node);
        Vector_for(&data->cases, i) {
            if (data->cases.data[i].isTransition)
                return true;
        }
        return false;
    }
    const DFGMultiDeleteByOffsetData *data = DFGNode_multiDeleteByOffsetData(node);
    Vector_for(&data->cases, i) {
        if (data->cases.data[i].newStructure)
            return true;
    }
    return false;
}
bool DFG_reallocatesStorage(const DFGMultiPutByOffsetData *data)
{
    Vector_for(&data->cases, i) {
        if (data->cases.data[i].reallocates)
            return true;
    }
    return false;
}

static bool isWatchingHavingABadTime(DFGGraph *g, const DFGNode *node)
{
    JSGlobalObject *ctx = DFG_globalObjectFor(g, node);
    return DFGGraph_isWatchingGlobalObjectWatchpoint(g, ctx, &JSGlobalObject_watchpoints(ctx)->havingABadTimeWatchpointSet);
}

/// While the parser runs, Fixup may still widen an array mode, so each node that has one can do anything. Those that can only leave do not count.
static bool mayBeWidenedByFixup(const DFGGraph *g, const DFGNode *node)
{
    return g->planStage < DFG_AfterFixup && DFGNode_hasArrayMode(node) && node->op != DFG_CheckArray && node->op != DFG_CheckArrayOrEmpty;
}

/// Bun's fork: the InvalidationPoint of op_check_traps (opInfo 1) is the only place of its loop where a request to stop can put its breakpoint, so none before it stands for it.
static bool isVMTrapsBreakpointSite(const DFGNode *node) { return node->opInfo; }

void DFG_clobberize(DFGGraph *g, DFGNode *node, const DFGClobberizeVisitor *v)
{
    Clobberize c = { g, node, v };
    for (InlineCallFrame *f = node->origin.semantic.inlineCallFrame; f; f = f->directCaller.inlineCallFrame) {
        if (f->isClosureCall)
            readHeap(&c, stackAtRegister(f->stackOffset + CallFrameSlot_callee));
        if (InlineCallFrame_isVarargs(f))
            readHeap(&c, stackAtRegister(f->stackOffset + CallFrameSlot_argumentCountIncludingThis));
    }
    if (g->hasDebuggerEnabled)
        readHeap(&c, stackAt(operandOf(g->codeBlock->unlinkedCode->scopeRegister)));
    if (mayBeWidenedByFixup(g, node)) {
        clobberTop(&c);
        return;
    }

    bool hasVarArgs = DFGNode_hasVarArgs(node);
    uint32_t count = hasVarArgs ? (uint32_t)node->children.list.count : 3;
    DFGEdge child[4] = { { 0 } };
    for (uint32_t i = 0; i < count && i < 4; i++)
        child[i] = hasVarArgs ? *DFGGraph_varArgChild(g, node, i) : i < 3 ? node->children.child[i] : DFG_NO_EDGE;
    DFGUseKind use1 = DFGEdge_useKind(child[0]), use2 = DFGEdge_useKind(child[1]), use3 = DFGEdge_useKind(child[2]);
    bool hasDoubleResult = (node->flags & NodeResultMask) == NodeResultDouble;
    DFGAbstractHeap mapHeap = use1 == MapObjectUse ? TOP(JSMapFields) : TOP(JSSetFields);
    DFGAbstractHeap ownerHeap = !(uint32_t)node->opInfo ? TOP(JSMapFields) : TOP(JSSetFields);

    switch ((DFGNodeType)node->op) {
    case DFG_JSConstant: case DFG_DoubleConstant: case DFG_Int52Constant:
        defPure(&c, (uintptr_t)DFGNode_constant(node));
        return;

    case DFG_Identity: case DFG_IdentityWithProfile: case DFG_Phantom: case DFG_Check: case DFG_CheckVarargs: case DFG_ExtractOSREntryLocal: case DFG_CheckStructureImmediate:
        return;

    case DFG_ExtractCatchLocal:
        READ_AT(CatchLocals, (uint32_t)node->opInfo);
        return;

    case DFG_ClearCatchLocals:
        WRITE(CatchLocals);
        return;

    case DFG_LazyJSConstant: {
        const DFGLazyJSValue *value = DFGNode_lazyJSValue(node);
        defPure(&c, value->kind == DFG_KnownValue ? (uintptr_t)value->value : (uintptr_t)value->letters | 1);
        return;
    }

    case DFG_CompareEqPtr:
        defPure(&c, DFGNode_cellOperand(node)->value);
        return;

    case DFG_ArithIMul: case DFG_ArithPow: case DFG_GetScope: case DFG_SkipScope: case DFG_GetGlobalObject: case DFG_StringCharCodeAt: case DFG_StringCodePointAt:
    case DFG_StringIndexOf: case DFG_StringLastIndexOf: case DFG_StringStartsWith: case DFG_StringEndsWith: case DFG_CompareStrictEq: case DFG_SameValue: case DFG_IsEmpty:
    case DFG_IsEmptyStorage: case DFG_IsUndefinedOrNull: case DFG_IsBoolean: case DFG_IsNumber: case DFG_NumberIsInteger: case DFG_IsObject: case DFG_CheckInBounds:
    case DFG_CheckInBoundsInt52: case DFG_DoubleRep: case DFG_PurifyNaN: case DFG_Int52Rep: case DFG_BooleanToNumber: case DFG_FiatInt52: case DFG_MakeRope:
    case DFG_MakeAtomString: case DFG_StrCat: case DFG_ValueToInt32: case DFG_GetExecutable: case DFG_BottomValue: case DFG_SymbolToString: case DFG_NumberIsFinite:
    case DFG_NumberIsNaN: case DFG_NumberIsSafeInteger: case DFG_CompareBelow: case DFG_CompareBelowEq: case DFG_StringCharAt: case DFG_FunctionToString: case DFG_MapHash:
    case DFG_NormalizeMapKey: case DFG_ExtractValueFromWeakMapGet: case DFG_StringSlice: case DFG_StringSubstring: case DFG_StringSubstr: case DFG_ToUpperCase:
    case DFG_ToLowerCase: case DFG_ResolveRope:
        defPure(&c, 0);
        return;

    case DFG_ValueRep: case DFG_ArithAdd: case DFG_DoubleAsInt32: case DFG_UInt32ToNumber:
    case DFG_IsCellWithType:
    case DFG_ExtractFromTuple:
    case DFG_ConstantStoragePointer:
    case DFG_StringTrim:
    case DFG_NumberToStringWithValidRadixConstant:
    case DFG_DateGetInt32OrNaN:
    case DFG_CheckJSCast: case DFG_CheckNotJSCast:
        defPure(&c, node->opInfo);
        return;

    case DFG_TypeOfIsUndefined: case DFG_ToBoolean: case DFG_LogicalNot: case DFG_TypeOf:
        defPure(&c, (uintptr_t)DFG_globalObjectFor(g, node));
        return;

    case DFG_GetEvalScope:
    case DFG_GetGlobalThis:
    case DFG_HasStructureWithFlags:
        READ(World);
        return;

    case DFG_GlobalIsFinite: case DFG_GlobalIsNaN:
        if (use1 != UntypedUse)
            stopAt(node, "use kind");
        clobberTop(&c);
        return;

    case DFG_StringLocaleCompare:
        READ(World);
        WRITE(SideState);
        defPure(&c, 0);
        return;

    case DFG_ArithMin: case DFG_ArithMax:
        defPure(&c, 0);
        return;

    case DFG_AtomicsIsLockFree:
        if (use1 == Int32Use)
            defPure(&c, 0);
        else
            clobberTop(&c);
        return;

    case DFG_ArithUnary: case DFG_ArithRound: case DFG_ArithFloor: case DFG_ArithCeil: case DFG_ArithTrunc:
        if (use1 == DoubleRepUse)
            defPure(&c, node->opInfo);
        else
            clobberTop(&c);
        return;

    case DFG_ArithFRound: case DFG_ArithF16Round: case DFG_ArithSqrt:
        if (use1 == DoubleRepUse)
            defPure(&c, 0);
        else
            clobberTop(&c);
        return;

    case DFG_ArithAbs:
        if (use1 == Int32Use || use1 == DoubleRepUse)
            defPure(&c, node->opInfo);
        else
            clobberTop(&c);
        return;

    case DFG_ArithSign:
        if (use1 == Int32Use || use1 == DoubleRepUse)
            defPure(&c, 0);
        else
            clobberTop(&c);
        return;

    case DFG_ArithClz32:
        if (use1 == Int32Use || use1 == KnownInt32Use)
            defPure(&c, 0);
        else
            clobberTop(&c);
        return;

    case DFG_ArithNegate:
        if (use1 == Int32Use || use1 == DoubleRepUse || use1 == Int52RepUse)
            defPure(&c, node->opInfo);
        else
            clobberTop(&c);
        return;

    case DFG_ValueBitNot:
        if (use1 == HeapBigIntUse)
            defPure(&c, 0);
        else
            clobberTop(&c);
        return;

    case DFG_ArithBitNot:
        if (use1 == UntypedUse)
            clobberTop(&c);
        else
            defPure(&c, 0);
        return;

    case DFG_ArithBitAnd: case DFG_ArithBitOr: case DFG_ArithBitXor: case DFG_ArithBitLShift: case DFG_ArithBitRShift: case DFG_ArithBitURShift:
        if (use1 == UntypedUse || use2 == UntypedUse)
            clobberTop(&c);
        else
            defPure(&c, 0);
        return;

    case DFG_ArithRandom:
        READ(MathDotRandomState);
        WRITE(MathDotRandomState);
        return;

    case DFG_DateNow:
        READ(WallClock);
        WRITE(WallClock);
        return;

    case DFG_EnumeratorNextUpdatePropertyName:
        defPure(&c, (uint32_t)node->opInfo2);
        return;

    case DFG_EnumeratorNextUpdateIndexAndMode: case DFG_HasIndexedProperty:
        if (node->op == DFG_EnumeratorNextUpdateIndexAndMode) {
            uint32_t metadata = (uint32_t)node->opInfo2;
            if (metadata == JSPropertyNameEnumerator_OwnStructureMode && use1 == CellUse) {
                READ(JSObject_butterfly);
                READ(NamedProperties);
                READ(JSCell_structureID);
                return;
            }
            if (metadata != JSPropertyNameEnumerator_IndexedMode) {
                clobberTop(&c);
                return;
            }
        }
        clobberizeEnumeratorOrHasIndexed(c, child[0], child[1]);
        return;

    case DFG_StringFromCharCode:
        if (use1 == Int32Use || use1 == KnownInt32Use)
            defPure(&c, 0);
        else if (use1 == UntypedUse)
            clobberTop(&c);
        else
            stopAt(node, "use kind");
        return;

    case DFG_StringFromCodePoint:
        if (use1 == Int32Use || use1 == KnownInt32Use) {
            READ(World);
            WRITE(SideState);
            defPure(&c, 0);
        } else if (use1 == UntypedUse)
            clobberTop(&c);
        else
            stopAt(node, "use kind");
        return;

    case DFG_ArithDiv: case DFG_ArithMod: case DFG_ArithMul: case DFG_ArithSub:
        if (use1 == use2 && (use1 == Int32Use || use1 == Int52RepUse || use1 == DoubleRepUse))
            defPure(&c, node->opInfo);
        else if (use1 == UntypedUse || use2 == UntypedUse)
            clobberTop(&c);
        else
            stopAt(node, "use kinds");
        return;

    case DFG_CheckIsConstant:
        defPureOfChild(&c, (uintptr_t)DFGNode_constant(node));
        return;

    case DFG_CheckNotEmpty:
        defPureOfChild(&c, 0);
        return;

    case DFG_AssertInBounds: case DFG_AssertNotEmpty:
        WRITE(SideState);
        return;

    case DFG_CheckIdent:
        defPureOfChild(&c, node->opInfo);
        return;

    case DFG_KillStack:
        writeHeap(&c, stackAt(DFGNode_unlinkedOperand(node)));
        return;

    case DFG_MovHint: case DFG_ZombieHint: case DFG_ExitOK: case DFG_Upsilon: case DFG_Phi: case DFG_PhantomLocal: case DFG_SetArgumentDefinitely: case DFG_SetArgumentMaybe:
    case DFG_Jump: case DFG_Branch: case DFG_Switch: case DFG_EntrySwitch: case DFG_ForceOSRExit: case DFG_CheckBadValue: case DFG_Return: case DFG_Unreachable:
    case DFG_CheckTierUpInLoop: case DFG_CheckTierUpAtReturn: case DFG_CheckTierUpAndOSREnter: case DFG_LoopHint: case DFG_PutHint: case DFG_InitializeEntrypointArguments:
    case DFG_FilterCallLinkStatus: case DFG_FilterGetByStatus: case DFG_FilterPutByStatus: case DFG_FilterInByStatus: case DFG_FilterDeleteByStatus:
    case DFG_FilterCheckPrivateBrandStatus: case DFG_FilterSetPrivateBrandStatus:
        WRITE(SideState);
        return;

    case DFG_StoreBarrier:
        READ(JSCell_cellState);
        WRITE(JSCell_cellState);
        return;

    case DFG_FencedStoreBarrier:
        READ(Heap);
        WRITE(JSCell_cellState);
        return;

    case DFG_CheckTraps: case DFG_CountExecution:
        READ(InternalState);
        WRITE(InternalState);
        return;

    case DFG_InvalidationPoint:
        WRITE(SideState);
        if (!isVMTrapsBreakpointSite(node))
            defAt(&c, DFG_InvalidationPointLoc, TOP(Watchpoint_fire), NULL, (DFGLazyNode){ 0 }, NULL, NULL, DFGLazyNode_make(node));
        return;

    case DFG_Flush:
        readHeap(&c, stackAt(DFGNode_variableAccessData(node)->operand));
        WRITE(SideState);
        return;

    case DFG_NotifyWrite:
        WRITE(Watchpoint_fire);
        WRITE(SideState);
        return;

    case DFG_PushWithScope:
        READ(World);
        WRITE(HeapObjectCount);
        return;

    case DFG_CreateActivation:
        if (InferredValue_isStillValid(&((SymbolTable *)JSValue_asCell(DFGNode_cellOperand(node)->value))->singleton))
            WRITE(Watchpoint_fire);
        READ(HeapObjectCount);
        WRITE(HeapObjectCount);
        return;

    case DFG_CreateDirectArguments: case DFG_CreateScopedArguments: case DFG_CreateClonedArguments:
        READ(Stack);
        READ(HeapObjectCount);
        WRITE(HeapObjectCount);
        return;

    case DFG_PhantomDirectArguments: case DFG_PhantomClonedArguments:
        if (!DFG_isFTL(g) || !node->origin.semantic.inlineCallFrame)
            READ(Stack);
        READ(HeapObjectCount);
        WRITE(HeapObjectCount);
        return;

    case DFG_PhantomSpread: case DFG_PhantomNewArrayWithSpread: case DFG_PhantomNewArrayBuffer: case DFG_PhantomCreateRest: case DFG_CallObjectConstructor:
    case DFG_NewArrayWithSize: case DFG_NewArrayWithSizeAndStructure: case DFG_NewButterflyWithSize: case DFG_PhantomNewArrayWithButterfly: case DFG_PhantomNewButterflyWithSize:
    case DFG_NewObject: case DFG_NewInternalFieldObject: case DFG_NewPromise: case DFG_NewRegExp: case DFG_NewStringObject: case DFG_NewMap: case DFG_NewSet: case DFG_NewWeakMap:
    case DFG_NewWeakSet: case DFG_NewProxyObject: case DFG_PhantomNewObject: case DFG_MaterializeNewObject: case DFG_PhantomNewFunction: case DFG_PhantomNewGeneratorFunction:
    case DFG_PhantomNewAsyncFunction: case DFG_PhantomNewAsyncGeneratorFunction: case DFG_PhantomNewInternalFieldObject: case DFG_MaterializeNewInternalFieldObject:
    case DFG_PhantomNewPromise: case DFG_PhantomCreateActivation: case DFG_MaterializeCreateActivation: case DFG_PhantomNewRegExp: case DFG_NewBoundFunction:
    case DFG_AllocatePropertyStorage: case DFG_ReallocatePropertyStorage:
        READ(HeapObjectCount);
        WRITE(HeapObjectCount);
        return;

    case DFG_ToThis:
        READ(MiscFields);
        READ(HeapObjectCount);
        WRITE(HeapObjectCount);
        return;

    case DFG_TypeOfIsObject:
    case DFG_TypeOfIsFunction:
        READ(MiscFields);
        defExtra(&c, node->op == DFG_TypeOfIsObject ? DFG_TypeOfIsObjectLoc : DFG_TypeOfIsFunctionLoc, TOP(MiscFields), child[0], DFG_globalObjectFor(g, node), node);
        return;

    case DFG_IsCallable:
    case DFG_IsConstructor:
        READ(MiscFields);
        defPlace(&c, node->op == DFG_IsCallable ? DFG_IsCallableLoc : DFG_IsConstructorLoc, TOP(MiscFields), child[0], DFG_NO_EDGE, node);
        return;

    case DFG_ArrayIsArray:
        READ(MiscFields);
        WRITE(SideState);
        defPlace(&c, DFG_ArrayIsArrayLoc, TOP(MiscFields), child[0], DFG_NO_EDGE, node);
        return;

    case DFG_MatchStructure: case DFG_CheckStructureOrEmpty: case DFG_CheckStructure:
        READ(JSCell_structureID);
        return;

    case DFG_ArraySlice:
    case DFG_ArrayConcatArray: case DFG_ArrayConcatAppendOne:
        READ(MiscFields);
        READ(JSCell_indexingType);
        READ(JSCell_structureID);
        READ(JSObject_butterfly);
        READ(Butterfly_publicLength);
        READ(IndexedDoubleProperties);
        READ(IndexedInt32Properties);
        READ(IndexedContiguousProperties);
        if (node->op != DFG_ArraySlice)
            READ(IndexedArrayStorageProperties);
        READ(HeapObjectCount);
        WRITE(HeapObjectCount);
        return;

    case DFG_ArrayIncludes: case DFG_ArrayIndexOf: {
        uint8_t type = DFGNode_arrayMode(node).type;
        READ(MiscFields);
        READ(JSCell_indexingType);
        READ(JSCell_structureID);
        READ(JSObject_butterfly);
        READ(Butterfly_publicLength);
        if (type != Array_Double && type != Array_Int32 && type != Array_Contiguous)
            stopAt(node, "array mode");
        readHeap(&c, topOf(elementsHeap(type)));
        return;
    }

    case DFG_ArrayJoin: case DFG_GetById: case DFG_GetByIdFlush: case DFG_GetByIdMegamorphic: case DFG_GetByIdWithThis: case DFG_GetByIdWithThisMegamorphic: case DFG_GetByIdDirect:
    case DFG_GetByIdDirectFlush: case DFG_GetByValWithThis: case DFG_GetByValWithThisMegamorphic: case DFG_PutById: case DFG_PutByIdMegamorphic: case DFG_PutByIdWithThis:
    case DFG_PutByValWithThis: case DFG_PutByIdFlush: case DFG_PutByIdDirect: case DFG_PutGetterById: case DFG_PutSetterById: case DFG_PutGetterSetterById: case DFG_PutGetterByVal:
    case DFG_PutSetterByVal: case DFG_PutPrivateName: case DFG_PutPrivateNameById: case DFG_GetPrivateName: case DFG_GetPrivateNameById: case DFG_SetPrivateBrand:
    case DFG_DefineDataProperty: case DFG_DefineAccessorProperty: case DFG_ObjectDefineProperty: case DFG_ObjectDefinePropertyFromFields: case DFG_DeleteById: case DFG_DeleteByVal:
    case DFG_ArrayPush: case DFG_ArrayPop: case DFG_ArrayShift: case DFG_ArrayUnshift: case DFG_ArraySplice: case DFG_Call: case DFG_DirectCall: case DFG_TailCallInlinedCaller:
    case DFG_DirectTailCallInlinedCaller: case DFG_Construct: case DFG_DirectConstruct: case DFG_CallVarargs: case DFG_CallVarargsWithSpread: case DFG_CallForwardVarargs:
    case DFG_TailCallVarargsInlinedCaller: case DFG_TailCallForwardVarargsInlinedCaller: case DFG_ConstructVarargs: case DFG_ConstructForwardVarargs: case DFG_CallDirectEval:
    case DFG_CallCustomAccessorGetter: case DFG_CallCustomAccessorSetter: case DFG_ToPrimitive: case DFG_ToPropertyKey: case DFG_ToPropertyKeyOrNumber: case DFG_InByVal:
    case DFG_InByValMegamorphic: case DFG_EnumeratorInByVal: case DFG_EnumeratorHasOwnProperty: case DFG_InById: case DFG_InByIdMegamorphic: case DFG_HasPrivateName:
    case DFG_HasPrivateBrand: case DFG_HasOwnProperty: case DFG_ValueNegate: case DFG_SetFunctionName: case DFG_EnqueueAsyncGeneratorDriver: case DFG_GetDynamicVar:
    case DFG_PutDynamicVar: case DFG_ResolveScopeForHoistingFuncDeclInEval: case DFG_ResolveScope: case DFG_ToObject: case DFG_OpenAsyncFromSyncIterator:
    case DFG_GetPropertyEnumerator: case DFG_InstanceOfCustom: case DFG_ToNumeric: case DFG_NumberToStringWithRadix: case DFG_CreateThis: case DFG_CreatePromise:
    case DFG_CreateGenerator: case DFG_CreateAsyncGenerator: case DFG_InstanceOf: case DFG_InstanceOfMegamorphic: case DFG_ObjectKeys: case DFG_ObjectGetOwnPropertyNames:
    case DFG_ObjectGetOwnPropertySymbols: case DFG_ObjectToString: case DFG_ReflectOwnKeys: case DFG_ValueBitURShift: case DFG_EnumeratorGetByVal: case DFG_EnumeratorPutByVal:
    case DFG_NewArrayWithSpecies: case DFG_ObjectAssign: case DFG_RegExpSearch: case DFG_RegExpExec: case DFG_RegExpTest: case DFG_RegExpTestInline: case DFG_RegExpSplitFast:
    case DFG_RegExpStringIteratorNext: case DFG_StringSplit: case DFG_StringMatch: case DFG_StringSearch: case DFG_FunctionBind: case DFG_ResolvePromiseFirstResolving:
    case DFG_RejectPromiseFirstResolving: case DFG_FulfillPromiseFirstResolving:
    case DFG_NewRejectedPromise:
    case DFG_PromiseResolve: case DFG_PromiseReject: case DFG_PromiseThen: case DFG_PerformPromiseThen: case DFG_PerformPromiseThenOneHandler:
        clobberTop(&c);
        return;

    case DFG_StringValueOf:
        if (use1 == StringOrOtherUse) {
            READ(World);
            WRITE(SideState);
            defPure(&c, 0);
        } else
            clobberTop(&c);
        return;

    case DFG_ToNumber:
        if (use1 == StringUse)
            defPure(&c, 0);
        else
            clobberTop(&c);
        return;

    case DFG_CallNumberConstructor:
        if (use1 != UntypedUse)
            stopAt(node, "use kind");
        clobberTop(&c);
        return;

    case DFG_Inc: case DFG_Dec:
        if (use1 == Int32Use || use1 == Int52RepUse || use1 == DoubleRepUse || use1 == HeapBigIntUse)
            defPure(&c, 0);
        else if (use1 == UntypedUse)
            clobberTop(&c);
        else
            stopAt(node, "use kind");
        return;

    case DFG_ValueBitAnd: case DFG_ValueBitXor: case DFG_ValueBitOr: case DFG_ValueAdd: case DFG_ValueSub: case DFG_ValueMul: case DFG_ValueDiv: case DFG_ValueMod:
    case DFG_ValuePow: case DFG_ValueBitLShift: case DFG_ValueBitRShift:
        if (use1 == HeapBigIntUse && use2 == HeapBigIntUse) {
            READ(World);
            WRITE(SideState);
            defPure(&c, 0);
        } else
            clobberTop(&c);
        return;

    case DFG_AtomicsAdd: case DFG_AtomicsAnd: case DFG_AtomicsCompareExchange: case DFG_AtomicsExchange: case DFG_AtomicsLoad: case DFG_AtomicsOr: case DFG_AtomicsStore:
    case DFG_AtomicsSub: case DFG_AtomicsXor: {
        uint32_t children, storage = DFGNode_storageChildIndex(node);
        DFGEdge *all = DFGGraph_children(g, node, &children);
        if (storage >= children || !all[storage].word) {
            clobberTop(&c);
            return;
        }
        READ(TypedArrayProperties);
        READ(MiscFields);
        WRITE(TypedArrayProperties);
        return;
    }

    case DFG_Throw: case DFG_ThrowStaticError: case DFG_TailCall: case DFG_DirectTailCall: case DFG_TailCallVarargs: case DFG_TailCallForwardVarargs:
        READ(World);
        WRITE(SideState);
        return;

    case DFG_GetGetter:
        READ(GetterSetter_getter);
        defPlace(&c, DFG_GetterLoc, TOP(GetterSetter_getter), child[0], DFG_NO_EDGE, node);
        return;

    case DFG_GetSetter:
        READ(GetterSetter_setter);
        defPlace(&c, DFG_SetterLoc, TOP(GetterSetter_setter), child[0], DFG_NO_EDGE, node);
        return;

    case DFG_GetCallee: {
        DFGAbstractHeap heap = stackAtRegister(CallFrameSlot_callee);
        readHeap(&c, heap);
        defPlace(&c, DFG_StackLoc, heap, DFG_NO_EDGE, DFG_NO_EDGE, node);
        return;
    }

    case DFG_SetCallee:
        writeHeap(&c, stackAtRegister(CallFrameSlot_callee));
        return;

    case DFG_GetArgumentCountIncludingThis: {
        const InlineCallFrame *f = DFGNode_argumentsInlineCallFrame(node);
        DFGAbstractHeap heap = stackAtRegister(CallFrameSlot_argumentCountIncludingThis + (f ? f->stackOffset : 0));
        readHeap(&c, heap);
        defPlace(&c, DFG_StackPayloadLoc, heap, DFG_NO_EDGE, DFG_NO_EDGE, node);
        return;
    }

    case DFG_SetArgumentCountIncludingThis:
        writeHeap(&c, stackAtRegister(CallFrameSlot_argumentCountIncludingThis));
        return;

    case DFG_GetLocal:
    case DFG_GetStack: {
        DFGAbstractHeap heap = stackAt(node->op == DFG_GetStack ? DFGNode_stackAccessData(node)->operand : DFGNode_variableAccessData(node)->operand);
        readHeap(&c, heap);
        defPlace(&c, DFG_StackLoc, heap, DFG_NO_EDGE, DFG_NO_EDGE, node);
        return;
    }

    case DFG_SetLocal:
    case DFG_PutStack: {
        DFGAbstractHeap heap = stackAt(node->op == DFG_PutStack ? DFGNode_stackAccessData(node)->operand : DFGNode_variableAccessData(node)->operand);
        writeHeap(&c, heap);
        defPlace(&c, DFG_StackLoc, heap, DFG_NO_EDGE, DFG_NO_EDGE, DFGEdge_node(child[0]));
        return;
    }

    case DFG_VarargsLength:
        if (DFGEdge_useKind(*DFGNode_argumentsChild(node)) == KnownCellUse)
            READ(Butterfly_publicLength);
        else
            clobberTop(&c);
        return;

    case DFG_VarargsLengthWithSpread:
        READ(Butterfly_publicLength);
        if (hasPhantomSpreadOperand(&c))
            READ(Stack);
        return;

    case DFG_LoadVarargsWithSpread:
    case DFG_LoadVarargs:
    case DFG_ForwardVarargs: {
        const DFGLoadVarargsData *data = DFGNode_loadVarargsData(node);
        if (node->op == DFG_ForwardVarargs)
            READ(Stack);
        else if (node->op == DFG_LoadVarargsWithSpread) {
            READ(Butterfly_publicLength);
            READ(IndexedContiguousProperties);
            if (hasPhantomSpreadOperand(&c))
                READ(Stack);
        } else {
            DFGUseKind use = DFGEdge_useKind(*DFGNode_argumentsChild(node));
            if (use == KnownCellUse)
                READ(IndexedContiguousProperties);
            else if (use != OtherUse)
                clobberTop(&c);
        }
        writeHeap(&c, stackAtRegister(data->count));
        for (uint32_t i = data->limit; i--;)
            writeHeap(&c, stackAtRegister(data->start + (int32_t)i));
        return;
    }

    case DFG_GetByVal: case DFG_GetByValMegamorphic:
        clobberizeGetByVal(c, child[0], child[1]);
        return;

    case DFG_MultiGetByVal:
    case DFG_MultiPutByVal:
        clobberizeMultiByVal(c);
        return;

    case DFG_GetMyArgumentByVal: case DFG_GetMyArgumentByValOutOfBounds:
    case DFG_GetArgument:
        READ(Stack);
        return;

    case DFG_PutByValDirect: case DFG_PutByVal: case DFG_PutByValDirectResolved: case DFG_PutByValMegamorphic:
        clobberizePutByVal(c, child[0], child[1], DFGEdge_node(child[2]));
        return;

    case DFG_CheckPrivateBrand:
        READ(JSCell_structureID);
        defPlace(&c, DFG_CheckPrivateBrandLoc, TOP(JSCell_structureID), child[0], child[1], node);
        return;

    case DFG_CheckArrayOrEmpty: case DFG_CheckArray:
        READ(JSCell_indexingType);
        READ(JSCell_structureID);
        return;

    case DFG_CheckDetached:
        READ(MiscFields);
        return;

    case DFG_CheckTypeInfoFlags:
        READ(JSCell_typeInfoFlags);
        defPlace(&c, DFG_CheckTypeInfoFlagsLoc, TOP(JSCell_typeInfoFlags), child[0], DFG_NO_EDGE, node);
        return;

    case DFG_ParseInt:
        if ((use1 == StringUse || use1 == DoubleRepUse || use1 == Int32Use) && (!child[1].word || use2 == Int32Use))
            defPure(&c, 0);
        else
            clobberTop(&c);
        return;

    case DFG_ToIntegerOrInfinity: case DFG_ToLength:
        if (use1 == UntypedUse)
            clobberTop(&c);
        else
            defPure(&c, 0);
        return;

    case DFG_OverridesHasInstance:
        READ(JSCell_typeInfoFlags);
        defExtra(&c, DFG_OverridesHasInstanceLoc, TOP(JSCell_typeInfoFlags), child[0], DFG_globalObjectFor(g, node), node);
        return;

    case DFG_PutStructure:
        READ(JSObject_butterfly);
        WRITE(JSCell_structureID);
        WRITE(JSCell_typeInfoFlags);
        WRITE(JSCell_indexingType);
        if (Structure_transitionKind(DFGNode_transition(node)->next) == PropertyDeletion)
            WRITE(NamedProperties);
        return;

    case DFG_NukeStructureAndSetButterfly:
        WRITE(JSObject_butterfly);
        WRITE(JSCell_structureID);
        defPlace(&c, DFG_ButterflyLoc, TOP(JSObject_butterfly), child[0], DFG_NO_EDGE, DFGEdge_node(child[1]));
        return;

    case DFG_GetButterfly:
        READ(JSObject_butterfly);
        defPlace(&c, DFG_ButterflyLoc, TOP(JSObject_butterfly), child[0], DFG_NO_EDGE, node);
        return;

    case DFG_Arrayify: case DFG_ArrayifyToStructure:
        READ(JSCell_structureID);
        READ(JSCell_indexingType);
        READ(JSObject_butterfly);
        WRITE(JSCell_structureID);
        WRITE(JSCell_indexingType);
        WRITE(JSObject_butterfly);
        WRITE(Watchpoint_fire);
        return;

    case DFG_GetIndexedPropertyStorage:
        if (DFGNode_arrayMode(node).type == Array_String)
            stopAt(node, "array mode");
        READ(MiscFields);
        defPlace(&c, DFG_IndexedPropertyStorageLoc, TOP(MiscFields), child[0], DFG_NO_EDGE, node);
        return;

    case DFG_GetTypedArrayByteOffset:
    case DFG_GetTypedArrayByteOffsetAsInt52:
    case DFG_GetTypedArrayLengthAsInt52: {
        DFGArrayMode mode = DFGNode_arrayMode(node);
        if (mode.type == Array_ForceExit) {
            WRITE(SideState);
            return;
        }
        if (!DFGArrayMode_isSomeTypedArrayView(mode))
            stopAt(node, "array mode");
        clobberizeViewField(c, node->op == DFG_GetTypedArrayByteOffset ? DFG_TypedArrayByteOffsetLoc : node->op == DFG_GetTypedArrayByteOffsetAsInt52 ? DFG_TypedArrayByteOffsetInt52Loc : DFG_TypedArrayLengthInt52Loc,
            mode.mayBeResizable, child[0]);
        return;
    }

    case DFG_GetTypedArrayBuffer:
        READ(MiscFields);
        READ(JSObject_butterfly);
        READ(HeapObjectCount);
        WRITE(MiscFields);
        WRITE(JSObject_butterfly);
        WRITE(HeapObjectCount);
        return;

    case DFG_GetPrototypeOf:
        if (use1 != ArrayUse && use1 != FunctionUse && use1 != FinalObjectUse) {
            clobberTop(&c);
            return;
        }
        READ(JSCell_structureID);
        READ(JSObject_butterfly);
        READ(NamedProperties);
        defPlace(&c, DFG_PrototypeLoc, TOP(NamedProperties), child[0], DFG_NO_EDGE, node);
        return;

    case DFG_GetByOffset: case DFG_GetGetterSetterByOffset: {
        const DFGStorageAccessData *data = DFGNode_storageAccessData(node);
        DFGAbstractHeap heap = placeIn(AbstractHeap_NamedProperties, data->identifierNumber);
        readHeap(&c, heap);
        defExtra(&c, hasDoubleResult ? DFG_NamedPropertyDoubleLoc : DFG_NamedPropertyLoc, heap, child[1], g->planStage >= DFG_LICMAndLater ? data : NULL, node);
        return;
    }

    case DFG_MultiGetByOffset: {
        const DFGMultiGetByOffsetData *data = DFGNode_multiGetByOffsetData(node);
        DFGAbstractHeap heap = placeIn(AbstractHeap_NamedProperties, data->identifierNumber);
        READ(JSCell_structureID);
        READ(JSObject_butterfly);
        readHeap(&c, heap);
        defExtra(&c, hasDoubleResult ? DFG_NamedPropertyDoubleLoc : DFG_NamedPropertyLoc, heap, child[0], g->planStage >= DFG_LICMAndLater ? data : NULL, node);
        return;
    }

    case DFG_MultiPutByOffset: {
        const DFGMultiPutByOffsetData *data = DFGNode_multiPutByOffsetData(node);
        DFGAbstractHeap heap = placeIn(AbstractHeap_NamedProperties, data->identifierNumber);
        READ(JSCell_structureID);
        READ(JSObject_butterfly);
        writeHeap(&c, heap);
        if (writesStructures(node))
            WRITE(JSCell_structureID);
        if (DFG_reallocatesStorage(data))
            WRITE(JSObject_butterfly);
        defExtra(&c, use2 == DoubleRepUse ? DFG_NamedPropertyDoubleLoc : DFG_NamedPropertyLoc, heap, child[0], g->planStage >= DFG_LICMAndLater ? data : NULL, DFGEdge_node(child[1]));
        return;
    }

    case DFG_MultiDeleteByOffset:
        READ(JSCell_structureID);
        READ(JSObject_butterfly);
        WRITE_AT(NamedProperties, DFGNode_multiDeleteByOffsetData(node)->identifierNumber);
        if (writesStructures(node)) {
            WRITE(JSCell_structureID);
            WRITE(NamedProperties);
        }
        return;

    case DFG_PutByOffset: {
        const DFGStorageAccessData *data = DFGNode_storageAccessData(node);
        DFGAbstractHeap heap = placeIn(AbstractHeap_NamedProperties, data->identifierNumber);
        writeHeap(&c, heap);
        defExtra(&c, use3 == DoubleRepUse ? DFG_NamedPropertyDoubleLoc : DFG_NamedPropertyLoc, heap, child[1], g->planStage >= DFG_LICMAndLater ? data : NULL, DFGEdge_node(child[2]));
        return;
    }

    case DFG_GetArrayLength: {
        DFGArrayMode mode = DFGNode_arrayMode(node);
        if (mode.type >= Array_Undecided && mode.type <= Array_SlowPutArrayStorage) {
            READ(Butterfly_publicLength);
            defPlace(&c, DFG_ArrayLengthLoc, TOP(Butterfly_publicLength), child[0], DFG_NO_EDGE, node);
        } else if (mode.type == Array_String)
            defPure(&c, mode.word);
        else if (mode.type == Array_ForceExit)
            WRITE(SideState);
        else if (mode.type == Array_DirectArguments || mode.type == Array_ScopedArguments || DFGArrayMode_isSomeTypedArrayView(mode))
            clobberizeViewField(c, DFG_ArrayLengthLoc, DFGArrayMode_isSomeTypedArrayView(mode) && mode.mayBeResizable, child[0]);
        else
            stopAt(node, "array mode");
        return;
    }

    case DFG_DataViewGetByteLength: case DFG_DataViewGetByteLengthAsInt52:
        clobberizeViewField(c, node->op == DFG_DataViewGetByteLength ? DFG_DataViewByteLengthLoc : DFG_DataViewByteLengthAsInt52Loc, node->opInfo, child[0]);
        return;

    case DFG_GetUndetachedTypeArrayLength: {
        DFGArrayMode mode = DFGNode_arrayMode(node);
        if (!DFGArrayMode_isSomeTypedArrayView(mode) || mode.mayBeResizable)
            stopAt(node, "array mode");
        mode.action = Array_Read;
        defPure(&c, mode.word);
        return;
    }

    case DFG_GetVectorLength: {
        uint8_t type = DFGNode_arrayMode(node).type;
        if (type != Array_ArrayStorage && type != Array_SlowPutArrayStorage)
            stopAt(node, "array mode");
        READ(Butterfly_vectorLength);
        defPlace(&c, DFG_VectorLengthLoc, TOP(Butterfly_vectorLength), child[0], DFG_NO_EDGE, node);
        return;
    }

    case DFG_GetClosureVar: {
        DFGAbstractHeap heap = placeIn(AbstractHeap_ScopeProperties, (uint32_t)node->opInfo);
        readHeap(&c, heap);
        defPlace(&c, hasDoubleResult ? DFG_ClosureVariableDoubleLoc : DFG_ClosureVariableLoc, heap, child[0], DFG_NO_EDGE, node);
        return;
    }

    case DFG_PutClosureVar: {
        DFGAbstractHeap heap = placeIn(AbstractHeap_ScopeProperties, (uint32_t)node->opInfo);
        writeHeap(&c, heap);
        defPlace(&c, use2 == DoubleRepUse ? DFG_ClosureVariableDoubleLoc : DFG_ClosureVariableLoc, heap, child[0], DFG_NO_EDGE, DFGEdge_node(child[1]));
        return;
    }

    case DFG_GetInternalField: {
        DFGAbstractHeap heap = placeIn(AbstractHeap_JSInternalFields, (uint32_t)node->opInfo);
        readHeap(&c, heap);
        defPlace(&c, hasDoubleResult ? DFG_InternalFieldObjectDoubleLoc : DFG_InternalFieldObjectLoc, heap, child[0], DFG_NO_EDGE, node);
        return;
    }

    case DFG_PutInternalField: {
        DFGAbstractHeap heap = placeIn(AbstractHeap_JSInternalFields, (uint32_t)node->opInfo);
        writeHeap(&c, heap);
        defPlace(&c, use2 == DoubleRepUse ? DFG_InternalFieldObjectDoubleLoc : DFG_InternalFieldObjectLoc, heap, child[0], DFG_NO_EDGE, DFGEdge_node(child[1]));
        return;
    }

    case DFG_GetRegExpObjectLastIndex:
        READ(RegExpObject_lastIndex);
        defPlace(&c, DFG_RegExpObjectLastIndexLoc, TOP(RegExpObject_lastIndex), child[0], DFG_NO_EDGE, node);
        return;

    case DFG_SetRegExpObjectLastIndex:
        WRITE(RegExpObject_lastIndex);
        defPlace(&c, DFG_RegExpObjectLastIndexLoc, TOP(RegExpObject_lastIndex), child[0], DFG_NO_EDGE, DFGEdge_node(child[1]));
        return;

    case DFG_RecordRegExpCachedResult:
        WRITE(RegExpState);
        return;

    case DFG_GetFromArguments: {
        DFGAbstractHeap heap = placeIn(AbstractHeap_DirectArgumentsProperties, (uint32_t)node->opInfo);
        readHeap(&c, heap);
        defPlace(&c, DFG_DirectArgumentsLoc, heap, child[0], DFG_NO_EDGE, node);
        return;
    }

    case DFG_PutToArguments: {
        DFGAbstractHeap heap = placeIn(AbstractHeap_DirectArgumentsProperties, (uint32_t)node->opInfo);
        writeHeap(&c, heap);
        defPlace(&c, DFG_DirectArgumentsLoc, heap, child[0], DFG_NO_EDGE, DFGEdge_node(child[1]));
        return;
    }

    case DFG_GetGlobalVar: case DFG_GetGlobalLexicalVariable: {
        DFGAbstractHeap heap = placeIn(AbstractHeap_Absolute, (intptr_t)DFGNode_variablePointer(node));
        readHeap(&c, heap);
        defPlace(&c, hasDoubleResult ? DFG_GlobalVariableDoubleLoc : DFG_GlobalVariableLoc, heap, DFG_NO_EDGE, DFG_NO_EDGE, node);
        return;
    }

    case DFG_PutGlobalVariable: {
        DFGAbstractHeap heap = placeIn(AbstractHeap_Absolute, (intptr_t)DFGNode_variablePointer(node));
        writeHeap(&c, heap);
        defPlace(&c, use2 == DoubleRepUse ? DFG_GlobalVariableDoubleLoc : DFG_GlobalVariableLoc, heap, DFG_NO_EDGE, DFG_NO_EDGE, DFGEdge_node(child[1]));
        return;
    }

    case DFG_GetCellButterflySlot:
        READ(IndexedContiguousProperties);
        return;

    case DFG_PutCellButterflySlot:
        WRITE(IndexedContiguousProperties);
        return;

    case DFG_ArraySortCompact:
    case DFG_ArraySortCommit: {
        uint8_t type = DFGNode_arrayMode(node).type;
        if (type != Array_Int32 && type != Array_Contiguous)
            stopAt(node, "array mode");
        READ(JSObject_butterfly);
        READ(Butterfly_publicLength);
        if (node->op == DFG_ArraySortCompact) {
            readHeap(&c, topOf(elementsHeap(type)));
            READ(HeapObjectCount);
            WRITE(HeapObjectCount);
            WRITE(IndexedContiguousProperties);
            return;
        }
        READ(IndexedContiguousProperties);
        WRITE(IndexedContiguousProperties);
        writeHeap(&c, topOf(elementsHeap(type)));
        return;
    }

    case DFG_MaterializeNewArrayWithButterfly:
    case DFG_NewArrayWithButterfly:
        READ(HeapObjectCount);
        WRITE(HeapObjectCount);
        defAt(&c, DFG_ArrayLengthLoc, TOP(Butterfly_publicLength), node, (DFGLazyNode){ 0 }, NULL, NULL, DFGLazyNode_make(DFGEdge_node(child[0])));
        return;

    case DFG_NewTypedArray: case DFG_NewTypedArrayBuffer:
        if (use1 == Int32Use || use1 == Int52RepUse) {
            READ(HeapObjectCount);
            WRITE(HeapObjectCount);
        } else if (use1 == UntypedUse)
            clobberTop(&c);
        else
            stopAt(node, "use kind");
        return;

    case DFG_NewArrayWithSpread:
        READ(HeapObjectCount);
        if (hasPhantomSpreadOperand(&c))
            READ(Stack);
        WRITE(HeapObjectCount);
        return;

    case DFG_Spread: {
        uint16_t spread = DFGEdge_node(child[0])->op;
        if (spread == DFG_PhantomNewArrayBuffer)
            READ(MiscFields);
        else if (spread == DFG_PhantomCreateRest) {
            READ(Stack);
            WRITE(HeapObjectCount);
        } else
            clobberTop(&c);
        return;
    }

    case DFG_NewArray:
    case DFG_NewArrayBuffer:
        clobberizeNewArray(c);
        return;

    case DFG_CreateRest:
        if (!isWatchingHavingABadTime(g, node)) {
            clobberTop(&c);
            return;
        }
        READ(Stack);
        READ(HeapObjectCount);
        WRITE(HeapObjectCount);
        return;

    case DFG_ObjectCreate:
        READ(HeapObjectCount);
        WRITE(HeapObjectCount);
        WRITE(JSCell_structureID);
        WRITE(Watchpoint_fire);
        if (use1 == UntypedUse)
            WRITE(SideState);
        return;

    case DFG_NewSymbol:
        if (child[0].word && use1 != StringUse) {
            clobberTop(&c);
            return;
        }
        READ(HeapObjectCount);
        WRITE(HeapObjectCount);
        return;

    case DFG_NewRegExpUntyped:
        if (use1 != StringUse || use2 != StringUse) {
            clobberTop(&c);
            return;
        }
        READ(World);
        WRITE(SideState);
        WRITE(HeapObjectCount);
        return;

    case DFG_NewFunction: case DFG_NewGeneratorFunction: case DFG_NewAsyncGeneratorFunction: case DFG_NewAsyncFunction:
        if (InferredValue_isStillValid(&((FunctionExecutable *)JSValue_asCell(DFGNode_cellOperand(node)->value))->singleton))
            WRITE(Watchpoint_fire);
        READ(HeapObjectCount);
        WRITE(HeapObjectCount);
        return;

    case DFG_RegExpMatchFast:
    case DFG_RegExpExecSticky:
        READ(RegExpState);
        READ(RegExpObject_lastIndex);
        WRITE(RegExpState);
        WRITE(RegExpObject_lastIndex);
        return;

    case DFG_RegExpExecNonGlobalOrSticky: case DFG_RegExpMatchFastGlobal:
        READ(RegExpState);
        WRITE(RegExpState);
        return;

    case DFG_StringReplace: case DFG_StringReplaceAll: case DFG_StringReplaceRegExp:
        if (use1 != StringUse || use2 != RegExpObjectUse || use3 != StringUse) {
            clobberTop(&c);
            return;
        }
        READ(RegExpState);
        READ(RegExpObject_lastIndex);
        WRITE(RegExpState);
        WRITE(RegExpObject_lastIndex);
        return;

    case DFG_StringReplaceString:
        if (use3 != StringUse)
            clobberTop(&c);
        return;

    case DFG_StringAt:
        defPure(&c, DFGNode_arrayMode(node).word);
        return;

    case DFG_StringIteratorNext: case DFG_StringIteratorNextWithUndefined:
        return;

    case DFG_CompareEq: case DFG_CompareLess: case DFG_CompareLessEq: case DFG_CompareGreater: case DFG_CompareGreaterEq:
        if (use1 == StringUse && use2 == StringUse) {
            READ(HeapObjectCount);
            WRITE(HeapObjectCount);
            return;
        }
        if (use1 == UntypedUse && use2 == UntypedUse) {
            clobberTop(&c);
            return;
        }
        defPure(&c, node->op == DFG_CompareEq ? (uintptr_t)DFG_globalObjectFor(g, node) : 0);
        return;

    case DFG_ToString: case DFG_CallStringConstructor:
        if (use1 == CellUse || use1 == UntypedUse)
            clobberTop(&c);
        else if (use1 == KnownPrimitiveUse)
            WRITE(SideState);
        else if (use1 == StringObjectUse || use1 == StringOrStringObjectUse || use1 == StringOrOtherUse || use1 == Int32Use || use1 == Int52RepUse || use1 == DoubleRepUse || use1 == NotCellUse)
            defPure(&c, 0);
        else
            stopAt(node, "use kind");
        return;

    case DFG_MapGet:
        readHeap(&c, mapHeap);
        defAt(&c, DFG_MapEntryKeyLoc, mapHeap, DFGEdge_node(child[0]), DFGLazyNode_make(DFGEdge_node(child[1])), DFGEdge_node(child[2]), NULL, DFGLazyNode_make(node));
        return;

    case DFG_LoadMapValue:
        READ(JSMapFields);
        defPlace(&c, DFG_LoadMapValueLoc, TOP(JSMapFields), child[0], DFG_NO_EDGE, node);
        return;

    case DFG_MapIteratorNext:
        readHeap(&c, use2 == MapObjectUse ? TOP(JSMapFields) : TOP(JSSetFields));
        return;

    case DFG_MapIteratorKey:
        readHeap(&c, ownerHeap);
        defPlace(&c, DFG_MapIteratorKeyLoc, ownerHeap, child[0], child[1], node);
        return;

    case DFG_MapIteratorValue:
        READ(JSMapFields);
        defPlace(&c, DFG_MapIteratorValueLoc, TOP(JSMapFields), child[0], child[1], node);
        return;

    case DFG_MapStorage:
    case DFG_MapStorageOrSentinel:
        readHeap(&c, mapHeap);
        defExtra(&c, DFG_MapStorageLoc, mapHeap, child[0], (void *)(uintptr_t)(node->op == DFG_MapStorage), node);
        return;

    case DFG_MapIterationNext:
        readHeap(&c, ownerHeap);
        writeHeap(&c, ownerHeap);
        defPlace(&c, DFG_MapIterationNextLoc, ownerHeap, child[0], child[1], node);
        return;

    case DFG_MapIterationEntry:
    case DFG_MapIterationEntryKey:
    case DFG_MapIterationEntryValue:
        readHeap(&c, ownerHeap);
        defPlace(&c, node->op == DFG_MapIterationEntry ? DFG_MapIterationEntryLoc : node->op == DFG_MapIterationEntryKey ? DFG_MapIterationEntryKeyLoc : DFG_MapIterationEntryValueLoc, ownerHeap, child[0], DFG_NO_EDGE, node);
        return;

    case DFG_WeakMapGet: {
        DFGAbstractHeap heap = use1 == WeakMapObjectUse ? TOP(JSWeakMapFields) : TOP(JSWeakSetFields);
        readHeap(&c, heap);
        defPlace(&c, DFG_WeakMapGetLoc, heap, child[0], child[1], node);
        return;
    }

    case DFG_MapOrSetSize:
        readHeap(&c, mapHeap);
        defPlace(&c, DFG_MapOrSetSizeLoc, mapHeap, child[0], DFG_NO_EDGE, node);
        return;

    case DFG_GetRegExpFlag:
        READ(MiscFields);
        defExtra(&c, DFG_GetRegExpFlagLoc, TOP(MiscFields), child[0], (void *)(uintptr_t)node->opInfo, node);
        return;

    case DFG_SetAdd:
    case DFG_MapSet: {
        DFGAbstractHeap heap = node->op == DFG_MapSet ? TOP(JSMapFields) : TOP(JSSetFields);
        writeHeap(&c, heap);
        defPlace(&c, DFG_MapEntryValueLoc, heap, child[0], child[1], node);
        return;
    }

    case DFG_MapOrSetDelete:
        writeHeap(&c, mapHeap);
        return;

    case DFG_WeakSetAdd:
    case DFG_WeakMapSet: {
        DFGAbstractHeap heap = node->op == DFG_WeakMapSet ? TOP(JSWeakMapFields) : TOP(JSWeakSetFields);
        if (use2 != ObjectUse) {
            READ(World);
            WRITE(SideState);
        }
        writeHeap(&c, heap);
        defPlace(&c, DFG_WeakMapGetLoc, heap, child[0], child[1], DFGEdge_node(child[node->op == DFG_WeakMapSet ? 2 : 1]));
        return;
    }

    case DFG_DateGetStorage:
        READ(JSDateFields);
        defPlace(&c, DFG_DateFieldLoc, placeIn(AbstractHeap_JSDateFields, node->opInfo ? DateField_UTCBreakdown : DateField_LocalBreakdown), child[0], DFG_NO_EDGE, node);
        return;

    case DFG_DateGetTime: case DFG_DateGetMilliseconds:
        READ(JSDateFields);
        defPlace(&c, DFG_DateFieldLoc, placeIn(AbstractHeap_JSDateFields, node->op == DFG_DateGetTime ? DateField_TimeValue : DateField_Milliseconds), child[0], DFG_NO_EDGE, node);
        return;

    case DFG_DateSetTime:
        WRITE(JSDateFields);
        return;

    case DFG_DataViewGetFloat: case DFG_DataViewGetInt: {
        DFGDataViewData data = { .asQuadWord = node->opInfo };
        READ(MiscFields);
        READ(TypedArrayProperties);
        if (data.isResizable) {
            WRITE(MiscFields);
            WRITE(TypedArrayProperties);
            return;
        }
        defAt(&c, toOutOfBoundsSaneChain(node, indexedPropertyLoc(node)), placeIn(AbstractHeap_TypedArrayProperties, (int64_t)data.asQuadWord), DFGEdge_node(child[0]), DFGLazyNode_make(DFGEdge_node(child[1])), DFGEdge_node(child[2]),
            NULL, DFGLazyNode_make(node));
        return;
    }

    case DFG_DataViewSet:
    case DFG_TypedArraySet:
        READ(MiscFields);
        READ(TypedArrayProperties);
        if (node->op == DFG_DataViewSet && (DFGDataViewData){ .asQuadWord = node->opInfo }.isResizable)
            WRITE(MiscFields);
        WRITE(TypedArrayProperties);
        return;

    case DFG_NewResolvedPromise:
        if (!node->opInfo) {
            clobberTop(&c);
            return;
        }
        READ(HeapObjectCount);
        WRITE(HeapObjectCount);
        return;

    case DFG_NODE_TYPE_COUNT:
        break;
    }
    stopAt(node, "no rule");
}

typedef struct Overlap { DFGAbstractHeap heap; bool result; } Overlap;
static void noteOverlap(void *data, DFGAbstractHeap h)
{
    Overlap *o = data;
    o->result = o->result || DFGAbstractHeap_overlaps(o->heap, h);
}

bool DFG_accessesOverlap(DFGGraph *g, DFGNode *node, DFGAbstractHeap h)
{
    Overlap o = { h, false };
    DFG_clobberize(g, node, &(DFGClobberizeVisitor){ .data = &o, .read = noteOverlap, .write = noteOverlap });
    return o.result;
}

bool DFG_writesOverlap(DFGGraph *g, DFGNode *node, DFGAbstractHeap h)
{
    Overlap o = { h, false };
    DFG_clobberize(g, node, &(DFGClobberizeVisitor){ .data = &o, .write = noteOverlap });
    return o.result;
}

static void noteWholeHeap(void *data, DFGAbstractHeap h) { *(bool *)data |= h.kind == AbstractHeap_World || h.kind == AbstractHeap_Heap; }

bool DFG_clobbersHeap(DFGGraph *g, DFGNode *node)
{
    bool result = false;
    DFG_clobberize(g, node, &(DFGClobberizeVisitor){ .data = &result, .write = noteWholeHeap });
    return result;
}

static void noteVisibleWrite(void *data, DFGAbstractHeap h) { *(bool *)data |= h.kind != AbstractHeap_SideState && h.kind != AbstractHeap_HeapObjectCount; }

/// The hints of the parser count, although they write nothing that a program sees. Births and barriers do not, although they write.
bool DFG_clobbersExitState(DFGGraph *g, DFGNode *node)
{
    switch ((uint32_t)node->op) {
    case DFG_InitializeEntrypointArguments: case DFG_MovHint: case DFG_ZombieHint: case DFG_PutHint: case DFG_KillStack:
        return true;
    case DFG_SetLocal: case DFG_PutStack: case DFG_ArrayifyToStructure: case DFG_Arrayify: case DFG_NewObject: case DFG_NewInternalFieldObject: case DFG_NewPromise:
    case DFG_NewRegExp: case DFG_NewMap: case DFG_NewSet: case DFG_NewWeakMap: case DFG_NewWeakSet: case DFG_NewProxyObject: case DFG_NewStringObject: case DFG_NewBoundFunction:
    case DFG_PhantomNewObject: case DFG_MaterializeNewObject: case DFG_PhantomNewFunction: case DFG_PhantomNewGeneratorFunction: case DFG_PhantomNewAsyncGeneratorFunction:
    case DFG_PhantomNewAsyncFunction: case DFG_PhantomNewInternalFieldObject: case DFG_PhantomNewPromise: case DFG_MaterializeNewInternalFieldObject:
    case DFG_PhantomCreateActivation: case DFG_MaterializeCreateActivation: case DFG_PhantomNewRegExp: case DFG_CountExecution: case DFG_StoreBarrier: case DFG_FencedStoreBarrier:
    case DFG_AllocatePropertyStorage: case DFG_ReallocatePropertyStorage: case DFG_FilterCallLinkStatus: case DFG_FilterGetByStatus: case DFG_FilterPutByStatus:
    case DFG_FilterInByStatus: case DFG_FilterDeleteByStatus: case DFG_FilterCheckPrivateBrandStatus: case DFG_FilterSetPrivateBrandStatus:
        return false;
    case DFG_NewRegExpUntyped:
        return DFGEdge_useKind(node->children.child[0]) != StringUse || DFGEdge_useKind(node->children.child[1]) != StringUse;
    case DFG_CreateActivation:
        return InferredValue_isStillValid(&((SymbolTable *)JSValue_asCell(DFGNode_cellOperand(node)->value))->singleton);
    case DFG_NewFunction: case DFG_NewGeneratorFunction: case DFG_NewAsyncGeneratorFunction: case DFG_NewAsyncFunction:
        return InferredValue_isStillValid(&((FunctionExecutable *)JSValue_asCell(DFGNode_cellOperand(node)->value))->singleton);
    }
    bool result = false;
    DFG_clobberize(g, node, &(DFGClobberizeVisitor){ .data = &result, .write = noteVisibleWrite });
    return result;
}

/// PreciseLocalClobberize: the rules of DFG_clobberize() for the stack, with "reads the stack" and "reads the world" taken apart into operands.
typedef struct LocalClobberize { DFGGraph *g; DFGNode *node; const DFGLocalClobberizeVisitor *v; } LocalClobberize;

static void readOperand(const LocalClobberize *c, DFGOperand o) { if (c->v->read) c->v->read(c->v->data, o); }
static void readRegister(const LocalClobberize *c, int32_t r) { readOperand(c, operandOf((VirtualRegister)r)); }

static bool isInFrame(const DFGGraph *g, DFGOperand o)
{
    if (o.kind == DFG_OPERAND_LOCAL)
        return (uint32_t)o.value < g->operands.locals;
    return o.kind != DFG_OPERAND_ARGUMENT || o.value < 0 || (uint32_t)o.value < g->operands.arguments;
}

static void readWorld(const LocalClobberize *c, const DFGNode *node)
{
    const CodeBlock *code = c->g->codeBlock;
    if (!code->unlinkedCode->isStrict) {
        for (uint32_t i = code->numParameters; i--;)
            readOperand(c, (DFGOperand){ DFG_OPERAND_ARGUMENT, (int32_t)i });
    }
    for (int32_t i = 0; i < (int32_t)CallFrameSlot_thisArgument; i++)
        readRegister(c, i);
    for (InlineCallFrame *f = node->origin.semantic.inlineCallFrame; f;) {
        if (!f->baselineCodeBlock->unlinkedCode->isStrict) {
            for (uint32_t i = f->argumentsWithFixupCount; i--;)
                readRegister(c, f->stackOffset + CallFrameSlot_thisArgument + (int32_t)i);
        }
        if (f->isClosureCall)
            readRegister(c, f->stackOffset + CallFrameSlot_callee);
        if (InlineCallFrame_isVarargs(f))
            readRegister(c, f->stackOffset + CallFrameSlot_argumentCountIncludingThis);
        CodeOrigin *caller = InlineCallFrame_getCallerSkippingTailCalls(f, NULL);
        f = caller ? caller->inlineCallFrame : NULL;
    }
}

static void readFrame(const LocalClobberize *c, const InlineCallFrame *f, uint32_t numberOfArgumentsToSkip)
{
    if (!f) {
        for (uint32_t i = numberOfArgumentsToSkip; i < c->g->codeBlock->numParameters; i++)
            readOperand(c, (DFGOperand){ DFG_OPERAND_ARGUMENT, (int32_t)i });
        readRegister(c, CallFrameSlot_argumentCountIncludingThis);
        return;
    }
    for (uint32_t i = numberOfArgumentsToSkip; i < f->argumentsWithFixupCount; i++)
        readRegister(c, f->stackOffset + CallFrameSlot_thisArgument + (int32_t)i);
    if (InlineCallFrame_isVarargs(f))
        readRegister(c, f->stackOffset + CallFrameSlot_argumentCountIncludingThis);
}

static void readSpread(const LocalClobberize *c, const DFGNode *spread)
{
    const DFGNode *what = DFGEdge_node(spread->children.child[0]);
    if (!DFGNode_isPhantomAllocation(what)) {
        readWorld(c, spread);
        return;
    }
    if (what->op == DFG_PhantomNewArrayBuffer)
        return;
    if (what->op != DFG_PhantomCreateRest)
        stopAt(what, "what a spread reads");
    readFrame(c, what->origin.semantic.inlineCallFrame, (uint32_t)what->opInfo);
}

static void readSpreadOperands(const LocalClobberize *c, const DFGNode *node, uint32_t base)
{
    for (uint32_t i = base; i < node->children.list.count; i++) {
        const DFGNode *child = DFGEdge_node(*DFGGraph_varArgChild(c->g, node, i));
        if (child && child->op == DFG_PhantomSpread)
            readSpread(c, child);
    }
}

static void readForwardedArguments(const LocalClobberize *c)
{
    DFGNode *node = c->node;
    uint32_t op = node->op;
    bool isForwarding = op == DFG_ForwardVarargs || op == DFG_TailCallForwardVarargs;
    if (op == DFG_CallForwardVarargs || op == DFG_ConstructForwardVarargs || op == DFG_TailCallForwardVarargsInlinedCaller) {
        isForwarding = true;
        readWorld(c, node);
    }
    const DFGNode *arguments = DFGNode_hasArgumentsChild(node) ? DFGEdge_node(*DFGNode_argumentsChild(node)) : NULL;
    if (isForwarding && arguments && arguments->op == DFG_PhantomNewArrayWithSpread) {
        readSpreadOperands(c, arguments, 0);
        return;
    }
    if (isForwarding && arguments && arguments->op == DFG_PhantomSpread) {
        readSpread(c, arguments);
        return;
    }
    bool isMyArgument = op == DFG_GetMyArgumentByVal || op == DFG_GetMyArgumentByValOutOfBounds;
    readFrame(c, (arguments ? arguments : node)->origin.semantic.inlineCallFrame, isMyArgument ? (uint32_t)node->opInfo : 0);
}

static void readTop(const LocalClobberize *c)
{
    const DFGNode *node = c->node;
    switch ((uint32_t)node->op) {
    case DFG_PhantomDirectArguments: case DFG_PhantomClonedArguments:
        if (DFG_isFTL(c->g) && node->origin.semantic.inlineCallFrame)
            return;
        readForwardedArguments(c);
        return;
    case DFG_ForwardVarargs: case DFG_CallForwardVarargs: case DFG_ConstructForwardVarargs: case DFG_TailCallForwardVarargs: case DFG_TailCallForwardVarargsInlinedCaller:
    case DFG_GetMyArgumentByVal: case DFG_GetMyArgumentByValOutOfBounds: case DFG_CreateDirectArguments: case DFG_CreateScopedArguments: case DFG_CreateClonedArguments: case DFG_CreateRest:
        readForwardedArguments(c);
        return;
    case DFG_Spread:
        readSpread(c, node);
        return;
    case DFG_NewArrayWithSpread: case DFG_VarargsLengthWithSpread:
        readSpreadOperands(c, node, 0);
        return;
    case DFG_LoadVarargsWithSpread:
        readSpreadOperands(c, node, 1);
        return;
    case DFG_CallVarargsWithSpread:
        readWorld(c, node);
        readSpreadOperands(c, node, 2);
        return;
    case DFG_GetArgument: {
        const InlineCallFrame *f = node->origin.semantic.inlineCallFrame;
        uint32_t index = (uint32_t)node->opInfo, count = f ? f->argumentsWithFixupCount : c->g->codeBlock->numParameters;
        int32_t frame = f ? f->stackOffset : 0;
        if (index < count)
            readRegister(c, frame + CallFrameSlot_thisArgument + (int32_t)index);
        readRegister(c, frame + CallFrameSlot_argumentCountIncludingThis);
        return;
    }
    }
    readWorld(c, node);
}

static void localRead(void *data, DFGAbstractHeap h)
{
    const LocalClobberize *c = data;
    if (h.kind == AbstractHeap_Stack && !h.isTop) {
        DFGOperand o = DFGOperand_fromBits((uint64_t)h.payload);
        if (isInFrame(c->g, o))
            readOperand(c, o);
        return;
    }
    if (DFGAbstractHeap_overlaps(h, topOf(AbstractHeap_Stack)))
        readTop(c);
}

static void localWrite(void *data, DFGAbstractHeap h)
{
    const LocalClobberize *c = data;
    if (h.kind == AbstractHeap_Stack && !h.isTop) {
        DFGOperand o = DFGOperand_fromBits((uint64_t)h.payload);
        if (isInFrame(c->g, o) && c->v->unconditionalWrite)
            c->v->unconditionalWrite(c->v->data, o);
        return;
    }
    if (DFGAbstractHeap_overlaps(h, topOf(AbstractHeap_Stack)))
        stopAt(c->node, "a write to the stack without its place");
}

static void localDef(void *data, const DFGHeapLocation *at, const DFGLazyNode *value)
{
    const LocalClobberize *c = data;
    if (at->kind != DFG_StackLoc || !c->v->def)
        return;
    DFGOperand operand = DFGOperand_fromBits((uint64_t)at->heap.payload);
    if (isInFrame(c->g, operand))
        c->v->def(c->v->data, operand, *value);
}

void DFG_preciseLocalClobberize(DFGGraph *g, DFGNode *node, const DFGLocalClobberizeVisitor *v)
{
    LocalClobberize c = { g, node, v };
    DFG_clobberize(g, node, &(DFGClobberizeVisitor){ .data = &c, .read = localRead, .write = localWrite, .defLocation = v->def ? localDef : NULL });
}
