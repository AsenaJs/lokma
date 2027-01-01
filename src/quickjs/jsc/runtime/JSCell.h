/// The head of a cell on the new core, and who a cell is. From the description of JSCell.h and JSCellInlines.h in our own description (LGPL: not read), and after JSCast.h (BSD). The struct and
/// the bits are in value.h, ClassInfo in heap.h, Structure in layout.h.
#ifndef LOKMA_JSCELL_H
#define LOKMA_JSCELL_H
#include "layout.h"
#include "MarkedSpace.h"
#include "InternalFunction.h"

/// Of each class: who its cells are, what its Structure begins with (Structure_create), and what its Subspace has to know (IsoSubspace_initialize).
#define CLASS(name, ...) extern const ClassInfo name##_info; extern const TypeInfo name##_typeInfo; extern const HeapCellType name##_heapCellType;
#include "classes.def"

/// The head of a new cell, written as one word: StructureID, then the blob of the Structure, in which the cell is white. Before it the fields may hold rubbish: no collection comes between the
/// birth and the last store of the fields.
static inline void JSCell_initialize(JSCell *cell, const Structure *s)
{
    uint64_t head = (uint64_t)StructureID_encode(s) | (uint64_t)s->typeInfoBlob << 32;
    memcpy(cell, &head, sizeof head);
}

/// Another structure for a cell of the same type. The bits of the lock, the history of the cell's state and TypeInfoPerCellBit stay. The butterfly has to fit already
/// (JSObject_nukeStructureAndSetButterfly).
void JSCell_setStructure(VM *vm, JSCell *cell, Structure *s);

static inline bool JSCell_isObject(const JSCell *cell) { return cell->type >= FirstObjectType; }
static inline bool JSCell_isString(const JSCell *cell) { return cell->type == StringType; }
static inline bool JSCell_isSymbol(const JSCell *cell) { return cell->type == SymbolType; }
static inline bool JSCell_isHeapBigInt(const JSCell *cell) { return cell->type == HeapBigIntType; }
static inline bool JSCell_isGetterSetter(const JSCell *cell) { return cell->type == GetterSetterType; }
static inline bool JSCell_isCustomGetterSetter(const JSCell *cell) { return cell->type == CustomGetterSetterType; }
static inline bool JSCell_isProxy(const JSCell *cell) { return cell->type == ProxyObjectType || cell->type == GlobalProxyType; }

/// The way up the parents.
static inline bool ClassInfo_isSubClassOf(const ClassInfo *info, const ClassInfo *other)
{
    for (; info; info = info->parentClass) {
        if (info == other)
            return true;
    }
    return false;
}
/// inherits<T>(): by the types if those of `info` and all its heirs lie in a row, else by the way up. Not in a sweep.
static inline bool JSCell_inherits(const JSCell *cell, const ClassInfo *info)
{
    if (info->inheritsJSTypeRange[0] <= info->inheritsJSTypeRange[1])
        return cell->type >= info->inheritsJSTypeRange[0] && cell->type <= info->inheritsJSTypeRange[1];
    return ClassInfo_isSubClassOf(JSCell_classInfo(cell), info);
}
/// dynamicDowncast<T>(): the cell, or NULL if it is another one or no cell.
static inline void *JSValue_dynamicDowncast(JSValue v, const ClassInfo *info)
{
    return JSValue_isCell(v) && JSCell_inherits(JSValue_asCell(v), info) ? JSValue_asCell(v) : NULL;
}

/// What a class visits and tells that has nothing of its own: the Structure, and the size of its memory in the heap.
void JSCell_visitChildren(JSCell *cell, SlotVisitor *v);
size_t JSCell_estimatedSize(JSCell *cell);
/// `destroy` for objects of the host: the ClassInfo lies in the object, because the Structure may be swept already.
void JSDestructibleObject_destroy(VM *vm, JSCell *cell);
extern const HeapCellType JSDestructibleObject_heapCellType;
#endif
