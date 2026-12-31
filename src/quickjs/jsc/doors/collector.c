/// What the shared half asks of engine/core/collector.c, on the heap that collects. The unit of the engine includes this file behind the shared half, as jsc/runtime/JSAPI.c: most of these are
/// `static` there.
///
/// Not here: free_var_ref() (a variable is a slot of its environment and has no count; the modules for those of a module) and find_own_property() with find_own_property1() (their result is an entry of
/// today's layout; JSObject_getOwnPropertySlot of layout.h answers instead).
#include "MarkedSpace.h"

/// JS_IsLiveObject(): the last marking found it, or it was born since. No finalizer may ask it of another cell.
bool JS_IsLiveObject(JSRuntime *rt, JSValueConst value)
{
    (void)rt;
    return JS_IsObject(value) && HeapCell_isLive(JSValue_asCell(value));
}

/// A cell is known to the collector by the block that it lies in, from its birth to its sweep: no list is kept. A debug build stops for what is no whole cell of this runtime.
static void add_gc_object(JSRuntime *rt, JSGCObjectHeader *header, JSGCObjectTypeEnum type)
{
    (void)rt, (void)header, (void)type;
    ASSERT(HeapCell_vm(header) == rt && !HeapCell_isZapped(header) && HeapCell_isLive(header));
}
/// Out of a finalizer, for the cell that is being swept: it leaves no list.
static void remove_gc_object(JSGCObjectHeader *header) { (void)header; }

/// JSFunction_visitChildren goes through a function, and there is nothing native in it. A class of the host with these two would be marked without its edges, so they stop.
static void js_bytecode_function_mark(JSRuntime *rt, JSValueConst value, JS_MarkFunc *mark)
{
    (void)rt, (void)value, (void)mark;
    Heap_crash(__FILE__, __LINE__, "js_bytecode_function_mark: a function of the new core is a JSFunction");
}
static void js_bytecode_function_finalizer(JSRuntime *rt, JSValueConst value)
{
    (void)rt, (void)value;
    Heap_crash(__FILE__, __LINE__, "js_bytecode_function_finalizer: a function of the new core is a JSFunction");
}
