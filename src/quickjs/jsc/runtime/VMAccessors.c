#include "VM.h"

VMFields *VM_fields(VM *vm) { return &vm->fields; }
Heap *VM_heap(VM *vm) { return vm->heap; }
VMStructures *VM_structures(VM *vm) { return &vm->structures; }
VMBigInts *VM_bigInts(VM *vm) { return &vm->bigInts; }
VMTexts *VM_texts(VM *vm) { return &vm->texts; }
