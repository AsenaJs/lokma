/// Made-up structures and a graph that only writes down what is watched, for the tests of the abstract values. The bodies are those of the profiles, the watchpoints, the graph, the structures and the views, as small as they can be.
#ifndef ABSTRACT_WORLD_H
#define ABSTRACT_WORLD_H
#include "testing.h"
#include "dfg_abstract_value.h"
#include "dfg_array_mode.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

#define CHECK_EQ(a, b) ((uint64_t)(a) == (uint64_t)(b) ? (void)0 : (fprintf(stderr, "%s: 0x%llx, expected 0x%llx\n", #a, (unsigned long long)(a), (unsigned long long)(b)), Test_fail(__FILE__, __LINE__, #a " is " #b)))
#define B(n) (UINT64_C(1) << (n))

static const ClassInfo objectClass = { .className = "Object", .inheritsJSTypeRange = { 1, 0 } };
static const ClassInfo arrayClass = { .className = "Array", .parentClass = &objectClass, .inheritsJSTypeRange = { ArrayType, DerivedArrayType } };
static const ClassInfo viewClass = { .className = "Int8Array", .parentClass = &objectClass, .inheritsJSTypeRange = { Int8ArrayType, Int8ArrayType } };
static const ClassInfo resizableViewClass = { .className = "ResizableInt8Array", .parentClass = &viewClass, .inheritsJSTypeRange = { 1, 0 } };
static const ClassInfo textClass = { .className = "String", .inheritsJSTypeRange = { StringType, StringType } };

enum { STRUCTURES = 24 };
static const struct { uint8_t type, mode; bool mayWatch; const ClassInfo *classInfo; } structureRows[STRUCTURES] = {
    { FinalObjectType, 0x00, true, &objectClass }, { FinalObjectType, 0x00, false, &objectClass }, { FinalObjectType, 0x04, true, &objectClass }, { FinalObjectType, 0x08, true, &objectClass },
    { ArrayType, 0x03, true, &arrayClass }, { ArrayType, 0x05, true, &arrayClass }, { ArrayType, 0x07, true, &arrayClass }, { ArrayType, 0x09, true, &arrayClass }, { ArrayType, 0x0b, true, &arrayClass },
    { ArrayType, 0x0d, true, &arrayClass }, { ArrayType, 0x15, true, &arrayClass }, { ArrayType, 0x17, true, &arrayClass }, { ArrayType, 0x19, true, &arrayClass }, { ArrayType, 0x05, false, &arrayClass },
    { DerivedArrayType, 0x05, true, &arrayClass }, { ObjectType, 0x09, true, &objectClass }, { Int8ArrayType, 0x00, true, &viewClass }, { Int8ArrayType, 0x00, true, &resizableViewClass },
    { DirectArgumentsType, 0x00, true, &objectClass }, { ObjectType, 0x0a, true, &objectClass }, { ObjectType, 0x0c, true, &objectClass }, { JSFunctionType, 0x00, true, &objectClass },
    { StringType, 0x00, true, &textClass }, { SymbolType, 0x00, true, &textClass },
};
static _Alignas(16) Structure structures[STRUCTURES];
#define S(i) (&structures[i])

typedef struct World { DFGGraph g; Arena arena; CodeBlock code; bool watched[STRUCTURES]; uint64_t exits; bool chainIsSane; } World;
#define WORLD(g) ((World *)(void *)(g))
static RealmWatchpointSets realmSets;
static uint32_t indexOf(const Structure *s) { return (uint32_t)(s - structures); }

static void begin(World *w)
{
    memset(w, 0, sizeof *w);
    Arena_begin(&w->arena);
    w->g.arena = &w->arena;
    w->g.profiledBlock = &w->code;
    w->code.globalObject = (JSGlobalObject *)0x5000;
    for (uint32_t i = 0; i < STRUCTURES; i++) {
        uint32_t blob = structureRows[i].mode | (uint32_t)structureRows[i].type << 8;
        if (structures[i].classInfo)
            continue;
        structures[i].typeInfoBlob = blob;
        structures[i].classInfo = structureRows[i].classInfo;
    }
}
static void end(World *w) { Arena_end(&w->arena); }

bool Structure_dfgMayWatch(const Structure *s) { return structureRows[indexOf(s)].mayWatch; }
void DFGGraph_watch(DFGGraph *g, Structure *s) { WORLD(g)->watched[indexOf(s)] = true; }
bool DFGGraph_tryWatch(DFGGraph *g, Structure *s)
{
    if (!Structure_dfgMayWatch(s))
        return false;
    DFGGraph_watch(g, s);
    return true;
}
Structure *DFGGraph_registerStructure(DFGGraph *g, Structure *s) { (void)g; return s; }
void DFGGraph_assertIsRegistered(DFGGraph *g, Structure *s) { (void)g; CHECK(s >= structures && s < structures + STRUCTURES); }
Structure *DFGGraph_stringStructure(DFGGraph *g) { (void)g; return S(22); }
Structure *DFGGraph_symbolStructure(DFGGraph *g) { (void)g; return S(23); }
ArrayModes arrayModesFromStructure(const Structure *s)
{
    uint8_t type = (uint8_t)(s->typeInfoBlob >> 8);
    return type == Int8ArrayType ? UINT32_C(1) << 16 : UINT32_C(1) << (s->typeInfoBlob & 0x1f);
}
void PrintStream_printf(PrintStream *out, const char *format, ...)
{
    char text[2048];
    va_list list;
    va_start(list, format);
    int length = vsnprintf(text, sizeof text, format, list);
    va_end(list);
    out->write(out->opaque, text, (size_t)length);
}
static DFGFlushFormat format;
DFGFlushFormat DFGVariableAccessData_flushFormat(DFGVariableAccessData *v) { (void)v; return format; }
DFGNodeFlags DFG_resultFor(DFGFlushFormat f) { return f == FlushedDouble ? NodeResultDouble : f == FlushedInt52 ? NodeResultInt52 : NodeResultJS; }
SpeculatedType DFG_typeFilterForFlushFormat(DFGFlushFormat f)
{
    return f == FlushedInt32 ? SpecInt32Only : f == FlushedInt52 ? SpecInt52Any : f == FlushedDouble ? SpecFullDouble : f == FlushedCell ? SpecCellCheck : f == FlushedBoolean ? SpecBoolean : SpecBytecodeTop;
}
static DFGFrozenValue frozenRoom;
DFGFrozenValue *DFGGraph_freeze(DFGGraph *g, JSValue v)
{
    (void)g;
    frozenRoom = (DFGFrozenValue){ v, JSValue_isCell(v) ? S(5) : NULL, false };
    return &frozenRoom;
}

uintptr_t structureIDBase;
#endif
