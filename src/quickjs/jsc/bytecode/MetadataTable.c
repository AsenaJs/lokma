/// The records of a CodeBlock in one block of memory. After JavaScriptCore's bytecode/UnlinkedMetadataTable.h, UnlinkedMetadataTable.cpp, UnlinkedMetadataTableInlines.h, MetadataTable.h and
/// MetadataTable.cpp (two-clause BSD). The layout is drawn in profile.h.
#include "profile.h"
#include <assert.h>
#include <stdlib.h>

typedef struct { char bytes[4096]; } none;

enum {
    offsetTableEntries = numberOfBytecodesWithMetadata + 1,
    offset16TableSize = (offsetTableEntries * sizeof(uint16_t) + 3) & ~3u,
    offset32TableSize = (offsetTableEntries * sizeof(uint32_t) + 7) & ~7u,
    maxMetadataAlignment = 8,
};
#define LOKMA_ONE(name, operands, metadata, checkpoints, tmps) _Static_assert(_Alignof(metadata) <= maxMetadataAlignment, "a record of op_" #name);
FOR_EACH_BYTECODE_ID(LOKMA_ONE)
#undef LOKMA_ONE

static uint32_t roundUp(uint32_t value, uint32_t alignment) { return (value + alignment - 1) & ~(alignment - 1); }
static size_t valueProfileSize(const UnlinkedMetadataTable *m) { return (size_t)m->numValueProfiles * sizeof(ValueProfile); }
static uint32_t offsetTableSize(const UnlinkedMetadataTable *m) { return m->is32Bit ? offset16TableSize + offset32TableSize : offset16TableSize; }
static MetadataTable *tableInBuffer(const UnlinkedMetadataTable *m, uint8_t *buffer) { return (MetadataTable *)(void *)(buffer + (m->hasRecords ? valueProfileSize(m) : 0) + sizeof(MetadataTableLinkingData)); }
static uint32_t *offsetTable32(const MetadataTable *t) { return (uint32_t *)(uintptr_t)((const char *)t + offset16TableSize); }
static uint32_t getOffset(const MetadataTable *t, uint32_t i)
{
    uint32_t offset = t[i];
    return offset ? offset : offsetTable32(t)[i];
}
/// From the table to the end of the last record.
static uint32_t endOffset(const MetadataTable *t) { return getOffset(t, offsetTableEntries - 1); }

UnlinkedMetadataTable *UnlinkedMetadataTable_create(void)
{
    UnlinkedMetadataTable *m = calloc(1, sizeof *m);
    if (!m)
        return NULL;
    m->rawBuffer = calloc(1, offset32TableSize);
    if (!m->rawBuffer) {
        free(m);
        return NULL;
    }
    m->refCount = 1;
    m->didOptimize = TriState_Indeterminate;
    return m;
}

UnlinkedMetadataTable *UnlinkedMetadataTable_empty(void)
{
    UnlinkedMetadataTable *m = calloc(1, sizeof *m);
    if (!m)
        return NULL;
    m->refCount = 1;
    m->isFinalized = true;
    m->didOptimize = TriState_Indeterminate;
    return m;
}

void UnlinkedMetadataTable_ref(UnlinkedMetadataTable *m) { atomic_fetch_add_explicit(&m->refCount, 1, memory_order_relaxed); }
void UnlinkedMetadataTable_deref(UnlinkedMetadataTable *m)
{
    if (atomic_fetch_sub_explicit(&m->refCount, 1, memory_order_acq_rel) != 1)
        return;
    assert(!m->isLinked);
    free(m->rawBuffer);
    free(m);
}

static uint32_t *preprocessBuffer(const UnlinkedMetadataTable *m)
{
    assert(!m->isFinalized);
    return (uint32_t *)(void *)m->rawBuffer;
}

uint32_t UnlinkedMetadataTable_addEntry(UnlinkedMetadataTable *m, OpcodeID opcode)
{
    assert(opcode < numberOfBytecodesWithMetadata);
    m->hasMetadata = true;
    return preprocessBuffer(m)[opcode]++;
}

uint32_t UnlinkedMetadataTable_addValueProfile(UnlinkedMetadataTable *m)
{
    assert(!m->isFinalized);
    m->hasMetadata = true;
    return ++m->numValueProfiles;
}

uint32_t UnlinkedMetadataTable_numEntries(const UnlinkedMetadataTable *m, OpcodeID opcode)
{
    assert(opcode < numberOfBytecodesWithMetadata);
    return preprocessBuffer(m)[opcode];
}

static bool finalizeFailed(UnlinkedMetadataTable *m)
{
    free(m->rawBuffer);
    m->rawBuffer = NULL;
    m->hasMetadata = false;
    m->is32Bit = false;
    m->numValueProfiles = 0;
    return false;
}

bool UnlinkedMetadataTable_finalize(UnlinkedMetadataTable *m)
{
    uint32_t *counts = preprocessBuffer(m);
    m->isFinalized = true;
    if (!m->hasMetadata) {
        free(m->rawBuffer);
        m->rawBuffer = NULL;
        return true;
    }

    uint64_t offset = offset16TableSize;
    uint32_t offsets[offsetTableEntries];
    for (uint32_t i = 0; i < offsetTableEntries - 1; i++) {
        offsets[i] = (uint32_t)offset;
        if (!counts[i])
            continue;
        uint64_t alignment = opcodeTraits[i].metadataAlignment;
        offset = (offset + alignment - 1) & ~(alignment - 1);
        offset += (uint64_t)counts[i] * opcodeTraits[i].metadataSize;
        if (offset > UINT32_MAX)
            return finalizeFailed(m);
    }
    if (offset + offset32TableSize + valueProfileSize(m) > UINT32_MAX)
        return finalizeFailed(m);
    offsets[offsetTableEntries - 1] = (uint32_t)offset;
    m->is32Bit = offset > UINT16_MAX;

    uint8_t *newBuffer = malloc(sizeof(MetadataTableLinkingData) + offsetTableSize(m));
    if (!newBuffer)
        return finalizeFailed(m);
    MetadataTable *table = tableInBuffer(m, newBuffer);
    memset(table, 0, offsetTableSize(m));
    for (uint32_t i = 0; i < offsetTableEntries; i++) {
        if (m->is32Bit)
            offsetTable32(table)[i] = offsets[i] + offset32TableSize;
        else
            table[i] = (uint16_t)offsets[i];
    }
    free(m->rawBuffer);
    m->rawBuffer = newBuffer;
    return true;
}

static bool makeRoomForRecords(UnlinkedMetadataTable *m)
{
    const MetadataTable *offsets = tableInBuffer(m, m->rawBuffer);
    uint8_t *buffer = malloc(valueProfileSize(m) + sizeof(MetadataTableLinkingData) + endOffset(offsets));
    if (!buffer)
        return false;
    memcpy(buffer + valueProfileSize(m) + sizeof(MetadataTableLinkingData), offsets, offsetTableSize(m));
    free(m->rawBuffer);
    m->rawBuffer = buffer;
    m->hasRecords = true;
    return true;
}

MetadataTable *UnlinkedMetadataTable_link(UnlinkedMetadataTable *m)
{
    assert(m->isFinalized);
    if (!m->hasMetadata || (!m->hasRecords && !makeRoomForRecords(m)))
        return NULL;
    MetadataTable *first = tableInBuffer(m, m->rawBuffer);
    size_t profiles = valueProfileSize(m), end = endOffset(first);
    uint8_t *buffer = m->rawBuffer;
    if (m->isLinked) {
        buffer = malloc(profiles + sizeof(MetadataTableLinkingData) + end);
        if (!buffer)
            return NULL;
        memcpy(tableInBuffer(m, buffer), first, offsetTableSize(m));
    } else
        m->isLinked = true;
    MetadataTable *t = tableInBuffer(m, buffer);
    memset(buffer, 0, profiles);
    memset((char *)t + offsetTableSize(m), 0, end - offsetTableSize(m));
    UnlinkedMetadataTable_ref(m);
    MetadataTableLinkingData *data = MetadataTable_linkingData(t);
    data->unlinkedMetadata = m;
    atomic_init(&data->refCount, 1);
    return t;
}

void MetadataTable_ref(MetadataTable *t) { atomic_fetch_add_explicit(&MetadataTable_linkingData(t)->refCount, 1, memory_order_relaxed); }

static void unlinkTable(UnlinkedMetadataTable *m, MetadataTable *t)
{
    if (t == tableInBuffer(m, m->rawBuffer)) {
        assert(m->isLinked);
        m->isLinked = false;
        return;
    }
    free((char *)t - sizeof(MetadataTableLinkingData) - valueProfileSize(m));
}

void MetadataTable_deref(MetadataTable *t)
{
    if (atomic_fetch_sub_explicit(&MetadataTable_linkingData(t)->refCount, 1, memory_order_acq_rel) != 1)
        return;
    UnlinkedMetadataTable *m = MetadataTable_unlinkedMetadata(t);
    uint32_t count;
    OpCatch_Metadata *catches = MetadataTable_records(t, op_catch, &count);
    for (uint32_t i = 0; i < count; i++)
        ValueProfileAndVirtualRegisterBuffer_destroy(atomic_exchange_explicit(&catches[i].buffer, NULL, memory_order_relaxed));
    MetadataTable_linkingData(t)->unlinkedMetadata = NULL;
    unlinkTable(m, t);
    UnlinkedMetadataTable_deref(m);
}

void *MetadataTable_records(MetadataTable *t, OpcodeID opcode, uint32_t *count)
{
    assert(opcode < numberOfBytecodesWithMetadata);
    uint32_t begin = roundUp(getOffset(t, opcode), opcodeTraits[opcode].metadataAlignment), end = getOffset(t, opcode + 1);
    *count = end > begin ? (end - begin) / opcodeTraits[opcode].metadataSize : 0;
    return (char *)t + begin;
}

void *MetadataTable_get(MetadataTable *t, OpcodeID opcode, uint32_t metadataID)
{
    uint32_t count;
    char *records = MetadataTable_records(t, opcode, &count);
    assert(metadataID < count);
    return records + (size_t)metadataID * opcodeTraits[opcode].metadataSize;
}

uint32_t MetadataTable_offsetInTable(const UnlinkedMetadataTable *m, OpcodeID opcode, uint32_t metadataID)
{
    assert(m->isFinalized && m->hasMetadata && opcode < numberOfBytecodesWithMetadata);
    return roundUp(getOffset(tableInBuffer(m, m->rawBuffer), opcode), opcodeTraits[opcode].metadataAlignment) + metadataID * opcodeTraits[opcode].metadataSize;
}

size_t UnlinkedMetadataTable_sizeInBytesForGC(const UnlinkedMetadataTable *m)
{
    if (m->isFinalized && !m->hasMetadata)
        return 0;
    return offsetTableSize(m);
}

size_t MetadataTable_sizeInBytesForGC(const MetadataTable *t)
{
    const UnlinkedMetadataTable *m = MetadataTable_unlinkedMetadata(t);
    size_t result = valueProfileSize(m) + sizeof(MetadataTableLinkingData) + endOffset(t);
    return t == tableInBuffer(m, m->rawBuffer) ? result - offsetTableSize(m) : result;
}

static void constructNothing(void *record, const JSInstruction *i) { (void)record, (void)i; }
static void constructGetById(void *record, const JSInstruction *i) { (void)i, GetByIdModeMetadata_initialize(record); }
static void constructGetLength(void *record, const JSInstruction *i) { constructGetById(&((OpGetLength_Metadata *)record)->modeMetadata, i); }
static void constructInstanceof(void *record, const JSInstruction *i)
{
    OpInstanceof_Metadata *metadata = record;
    constructGetById(&metadata->hasInstanceModeMetadata, i);
    constructGetById(&metadata->prototypeModeMetadata, i);
}
static void constructIteratorOpen(void *record, const JSInstruction *i) { constructGetById(&((OpIteratorOpen_Metadata *)record)->modeMetadata, i); }
static void constructAsyncIteratorOpen(void *record, const JSInstruction *i) { constructGetById(&((OpAsyncIteratorOpen_Metadata *)record)->modeMetadata, i); }
static void constructIteratorNext(void *record, const JSInstruction *i)
{
    OpIteratorNext_Metadata *metadata = record;
    constructGetById(&metadata->doneModeMetadata, i);
    constructGetById(&metadata->valueModeMetadata, i);
}
static void constructNewArray(void *record, const JSInstruction *i) { (void)i, ArrayAllocationProfile_initializeIndexingMode(record, IsArray | UndecidedShape); }
static void constructNewArrayWithSpecies(void *record, const JSInstruction *i) { constructNewArray(&((OpNewArrayWithSpecies_Metadata *)record)->arrayAllocationProfile, i); }
static void constructScopeAccess(void *record, const JSInstruction *i)
{
    enum { getPutInfoOperand = 3, offsetOperand = 5 };
    OpGetFromScope_Metadata *metadata = record;
    metadata->getPutInfo = (GetPutInfo)i->operands[getPutInfoOperand];
    metadata->operand = (uint32_t)i->operands[offsetOperand];
}

typedef void MetadataConstructor(void *record, const JSInstruction *i);
#define METADATA_CONSTRUCTOR(metadata) _Generic((metadata *)NULL, \
    none *: NULL, \
    OpGetById_Metadata *: constructGetById, OpGetLength_Metadata *: constructGetLength, OpInstanceof_Metadata *: constructInstanceof, OpIteratorOpen_Metadata *: constructIteratorOpen, \
    OpAsyncIteratorOpen_Metadata *: constructAsyncIteratorOpen, OpIteratorNext_Metadata *: constructIteratorNext, ArrayAllocationProfile *: constructNewArray, \
    OpNewArrayWithSpecies_Metadata *: constructNewArrayWithSpecies, OpGetFromScope_Metadata *: constructScopeAccess, \
    OpCall_Metadata *: constructNothing, OpCallVarargs_Metadata *: constructNothing, OpSuperConstruct_Metadata *: constructNothing, OpAsyncIteratorNext_Metadata *: constructNothing, \
    OpGetByIdDirect_Metadata *: constructNothing, OpPutById_Metadata *: constructNothing, OpSetPrivateBrand_Metadata *: constructNothing, OpCheckPrivateBrand_Metadata *: constructNothing, \
    OpPutPrivateName_Metadata *: constructNothing, OpGetPrivateName_Metadata *: constructNothing, CachedCallee_Metadata *: constructNothing, OpCatch_Metadata *: constructNothing, \
    OpResolveScope_Metadata *: constructNothing, ObjectAllocationProfile *: constructNothing, ArrayProfile *: constructNothing, OpEnumerator_Metadata *: constructNothing, \
    OpToThis_Metadata *: constructNothing, OpJneqPtr_Metadata *: constructNothing, OpIteratorCloseCheck_Metadata *: constructNothing)

void MetadataTable_initializeRecord(MetadataTable *t, const JSInstruction *i)
{
    static MetadataConstructor *const constructors[numOpcodeIDs] = {
#define LOKMA_ONE(name, operands, metadata, checkpoints, tmps) METADATA_CONSTRUCTOR(metadata),
        FOR_EACH_BYTECODE_ID(LOKMA_ONE)
#undef LOKMA_ONE
    };
    MetadataConstructor *construct = constructors[i->opcodeID];
    if (construct)
        construct(MetadataTable_get(t, (OpcodeID)i->opcodeID, (uint32_t)i->metadataID), i);
}

void MetadataTable_forEachCallLinkInfo(MetadataTable *t, void (*each)(void *opaque, CallLinkInfo *info), void *opaque)
{
    static const uint8_t callLinkInfoOffsets[numOpcodeIDs] = {
#define CALL_LINK_INFO_OFFSET(metadata) _Generic((metadata *)NULL, \
    OpCall_Metadata *: 1 + (uint8_t)offsetof(OpCall_Metadata, callLinkInfo), OpCallVarargs_Metadata *: 1 + (uint8_t)offsetof(OpCallVarargs_Metadata, callLinkInfo), \
    OpSuperConstruct_Metadata *: 1 + (uint8_t)offsetof(OpSuperConstruct_Metadata, callLinkInfo), OpIteratorOpen_Metadata *: 1 + (uint8_t)offsetof(OpIteratorOpen_Metadata, callLinkInfo), \
    OpAsyncIteratorOpen_Metadata *: 1 + (uint8_t)offsetof(OpAsyncIteratorOpen_Metadata, callLinkInfo), OpIteratorNext_Metadata *: 1 + (uint8_t)offsetof(OpIteratorNext_Metadata, callLinkInfo), \
    OpAsyncIteratorNext_Metadata *: 1 + (uint8_t)offsetof(OpAsyncIteratorNext_Metadata, callLinkInfo), \
    none *: 0, OpGetById_Metadata *: 0, OpGetLength_Metadata *: 0, OpInstanceof_Metadata *: 0, ArrayAllocationProfile *: 0, OpNewArrayWithSpecies_Metadata *: 0, OpGetFromScope_Metadata *: 0, \
    OpGetByIdDirect_Metadata *: 0, OpPutById_Metadata *: 0, OpSetPrivateBrand_Metadata *: 0, OpCheckPrivateBrand_Metadata *: 0, OpPutPrivateName_Metadata *: 0, OpGetPrivateName_Metadata *: 0, \
    CachedCallee_Metadata *: 0, OpCatch_Metadata *: 0, OpResolveScope_Metadata *: 0, ObjectAllocationProfile *: 0, ArrayProfile *: 0, OpEnumerator_Metadata *: 0, OpToThis_Metadata *: 0, \
    OpJneqPtr_Metadata *: 0, OpIteratorCloseCheck_Metadata *: 0)
#define LOKMA_ONE(name, operands, metadata, checkpoints, tmps) CALL_LINK_INFO_OFFSET(metadata),
        FOR_EACH_BYTECODE_ID(LOKMA_ONE)
#undef LOKMA_ONE
    };
    for (uint32_t op = 0; op < numberOfBytecodesWithMetadata; op++) {
        if (!callLinkInfoOffsets[op])
            continue;
        uint32_t count;
        char *records = MetadataTable_records(t, (OpcodeID)op, &count);
        for (uint32_t i = 0; i < count; i++)
            each(opaque, (CallLinkInfo *)(void *)(records + (size_t)i * opcodeTraits[op].metadataSize + callLinkInfoOffsets[op] - 1));
    }
}
