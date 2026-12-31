/// Our own adaptation of the quickjs-ng interface (MIT licence).
/// The classes that quickjs-ng knows by number, on the new core: `rt->class_array` of today. A number leads to a ClassInfo, a ClassInfo to its number (classID).
#ifndef LOKMA_CLASS_TABLE_H
#define LOKMA_CLASS_TABLE_H
#ifndef LOKMA_CORE
#define LOKMA_CORE 1
#endif
#include "quickjs.h"
#include "JSCell.h"
#include "ClassID.h"

/// A class that was made at run time, by the library or by the host. Its objects are JSDestructibleObject if it has a finalizer. It keeps its address as long as the table is there.
typedef struct HostClass {
    ClassInfo info;
    VM *vm;
    JSClassFinalizer *finalizer;
    JSClassGCMark *gcMark;
    JSClassCall *call;
    const JSClassExoticMethods *exotic;
    char className[];
} HostClass;

typedef struct ClassTableEntry {
    /// NULL: the number is free.
    const ClassInfo *info;
    TypeInfo typeInfo;
    const HeapCellType *heapCellType;
    /// NULL for the classes of classes.def.
    HostClass *host;
    /// JSClassDef.call, or what js_class_set_call() has given; an object of the class has OverridesGetCallData then.
    JSClassCall *call;
} ClassTableEntry;

typedef struct ClassTable { VM *vm; ClassTableEntry *entries; uint32_t size; } ClassTable;

/// With all classes of classes.def. False without memory.
bool ClassTable_initialize(ClassTable *table, VM *vm);
/// After the last sweep: destroy() of an object asks its class.
void ClassTable_end(ClassTable *table);
/// JS_NewClass(): 0, or -1 for a number that is taken or too large, and without memory. `size` can grow: a realm has as many prototypes. `type` is HostObjectType for classes of the host;
/// a class of the library that is an object of JavaScriptCore of another kind has a row in classes.def and does not come here.
int ClassTable_newClass(ClassTable *table, JSClassID id, const JSClassDef *definition);
/// NULL for a free number.
static inline const ClassTableEntry *ClassTable_entry(const ClassTable *table, JSClassID id)
{
    return id < table->size && table->entries[id].info ? &table->entries[id] : NULL;
}
/// The class of the host behind a ClassInfo, or NULL.
HostClass *HostClass_of(const ClassInfo *info);
/// The bits that say which questions about an object go to the methods of its class.
uint32_t HostClass_flags(const JSClassDef *definition);

/// Doors of the library, for a class that is registered. js_class_set_call: the frames, frames.c. js_class_set_exotic: only a proxy gets its methods that way.
void js_class_set_call(JSRuntime *rt, int classID, JSClassCall *call), js_class_set_exotic(JSRuntime *rt, int classID, const JSClassExoticMethods *methods);

/// JS_GetClassID() for a cell that is an object.
const ClassInfo *JSObject_classInfoAlsoInSweep(const JSCell *cell);
static inline JSClassID JSCell_classID(const JSCell *cell) { return JSCell_classInfo(cell)->classID; }
#endif
