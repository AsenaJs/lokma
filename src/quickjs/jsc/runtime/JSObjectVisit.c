/// What the collector sees of an ordinary object: its structure, its butterfly, its slots. From our own description and 4.4; JSObject.cpp (LGPL) was not read. JSObject_visitButterfly() is the lists's.
#include "JSObjectElements.h"
#include "StructureInternals.h"

void JSObject_visitChildren(JSCell *cell, SlotVisitor *v);
void JSFinalObject_visitChildren(JSCell *cell, SlotVisitor *v);

void JSObject_visitChildren(JSCell *cell, SlotVisitor *v)
{
    JSObject *o = (JSObject *)(void *)cell;
    Structure *s = JSCell_structure(cell);
    SlotVisitor_appendCell(v, s);
    JSObject_visitButterfly(o, v);
    for (uint32_t i = 0, n = numberOfSlotsForMaxOffset(Structure_maxOffset(s), s->inlineCapacity); i < n; i++)
        SlotVisitor_append(v, __atomic_load_n(JSObject_locationForOffset(o, offsetForPropertyNumber(i, s->inlineCapacity)), __ATOMIC_RELAXED));
}
void JSFinalObject_visitChildren(JSCell *cell, SlotVisitor *v) { JSObject_visitChildren(cell, v); }
