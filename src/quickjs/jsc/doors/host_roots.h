/// Who holds what in the host, on the new core. The contract is in `engine/doors_roots_today.h`.
#ifndef LOKMA_DOORS_HOST_ROOTS_H
#define LOKMA_DOORS_HOST_ROOTS_H
struct JSModuleDef;
struct JSGCObjectHeader;
void js_module_edge(VM *vm, const void *owner, const struct JSModuleDef *to);
void js_module_edge_mark(VM *vm, const struct JSModuleDef *to, void (*mark)(VM *vm, struct JSGCObjectHeader *cell));
JSValue js_module_edge_value(const struct JSModuleDef *to);

typedef struct JSHeldCells { MarkedVector cells; } JSHeldCells;
static inline void js_held_add(VM *vm, JSHeldCells *held, const void *cell) { MarkedVector_append(vm, &held->cells, JSValue_fromCell(cell)); }
static inline void js_held_cut(JSHeldCells *held, size_t length) { held->cells.size = (uint32_t)length; }
static inline void js_held_end(JSHeldCells *held) { MarkedVector_end(&held->cells); }

bool js_proxy_is_callable(const JSObject *proxy);
JSValue js_bound_receiver(const JSObject *function);
void js_array_iterator_go_to(JSGlobalObject *ctx, JSObject *iterator, uint32_t index);
bool js_bigint_bits(const JSBigInt *number, bool *isNegative, uint64_t *bits);
#endif
