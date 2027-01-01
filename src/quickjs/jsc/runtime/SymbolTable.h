/// The names of a scope and their places, for the generator and for whoever makes scopes. After runtime/SymbolTable.h (three-clause BSD). No header of the borders is needed to
/// include it, so that the generator can be compiled in one unit with today's parser. The struct is in executable.h.
#ifndef LOKMA_SYMBOL_TABLE_H
#define LOKMA_SYMBOL_TABLE_H
#include <stdbool.h>
#include <stdint.h>
struct JSRuntime;
struct SymbolTable;
/// Protected until SymbolTable_release(): the generator holds it in memory that nobody marks. NULL: no memory.
struct SymbolTable *SymbolTable_create(struct JSRuntime *vm, uint8_t scopeType, bool usesSloppyEval);
void SymbolTable_release(struct JSRuntime *vm, struct SymbolTable *t);
uint32_t SymbolTable_takeNextScopeOffset(struct SymbolTable *t);
/// False: no memory. A name that is there already gets the new place, as with set().
bool SymbolTable_set(struct SymbolTable *t, uint32_t uid, uint8_t varKind, uint32_t offset, uint8_t attributes);
bool SymbolTable_find(const struct SymbolTable *t, uint32_t uid, uint8_t *varKind, uint32_t *offset);
/// `arguments` shares its parameters with this scope. Every parameter has the offset invalidScopeOffset until trySetArgumentOffset(). False: no memory.
bool SymbolTable_trySetArgumentsLength(struct JSRuntime *vm, struct SymbolTable *t, uint32_t length);
bool SymbolTable_trySetArgumentOffset(struct JSRuntime *vm, struct SymbolTable *t, uint32_t i, uint32_t offset);
uint32_t SymbolTable_scopeSize(const struct SymbolTable *t);
void SymbolTable_markIsNestedLexicalScope(struct SymbolTable *t);
#endif
