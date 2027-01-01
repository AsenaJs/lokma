/// The spaces and structures of texts, executables and code (the executables): each of these cells has an end of its own but no ClassInfo inside, so each kind needs a space whose sweep knows `destroy`.
/// After the IsoSubspaces and structures of runtime/VM.h (three-clause BSD). The VM has the pointer, NULL at first.
#ifndef LOKMA_CODE_SPACES_H
#define LOKMA_CODE_SPACES_H
#include "executable.h"
#include "layout.h"

typedef struct CodeSpaces CodeSpaces;
CodeSpaces **VM_codeSpaces(VM *vm);
/// Room for a cell of one of these kinds, its fields and its head not written yet. Never NULL.
void *VM_allocateCellFor(VM *vm, const Structure *structure);
/// The same for a JSGlobalLexicalEnvironment, whose Structure belongs to its realm.
struct JSGlobalLexicalEnvironment *VM_allocateGlobalLexicalEnvironment(VM *vm);
/// The one Structure of the runtime for the kind.
Structure *VM_structureForCellType(VM *vm, JSType type);
/// The space of the CodeBlocks, once there is one.
struct IsoSubspace *CodeSpaces_codeBlocks(VM *vm);
/// For the constraint of the VM that names its own structures, and behind Heap_destroy().
void CodeSpaces_visit(VM *vm, SlotVisitor *v), CodeSpaces_end(VM *vm);
/// Heap::codeBlockSet: every CodeBlock that is marked, or was born since the last collection.
void VM_forEachCodeBlock(VM *vm, void (*each)(void *opaque, CodeBlock *code), void *opaque_);
#endif
