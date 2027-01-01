/// What the host asks of the new core when it takes values apart: big numbers, Map and Set, bound functions, proxies, and three questions about the runtime (4.K9). The contracts are in
/// `engine/doors_values_today.h`, which has the bodies of today's core under the same names.
#ifndef LOKMA_DOORS_HOST_VALUES_H
#define LOKMA_DOORS_HOST_VALUES_H
#include "JSGlobalObject.h"

/// Zero has no words and no sign, as a JSBigInt has it.
typedef struct JSBigWords { bool is_negative; uint32_t length; const uint64_t *words; } JSBigWords;
static inline uint64_t js_big_word(const JSBigWords *number, uint32_t index) { return index < number->length ? number->words[index] : 0; }
void js_big_words(JSValue v, JSBigWords *out);
JSValue js_big_from_words(JSGlobalObject *ctx, bool is_negative, const uint64_t *words, size_t length);
size_t js_big_size(JSValue v);

JSValue js_wrapped_value(const JSObject *wrapper);

uint32_t js_dense_length(const JSObject *p);
JSValue js_dense_element(const JSObject *p, uint32_t index);
bool js_is_dense(const JSObject *p);
uint32_t js_next_index(VM *vm, JSObject *p, uint32_t from, uint32_t end);
uint32_t js_sparse_indices(VM *vm, JSObject *p, bool only_enumerable, uint32_t *indices);
typedef struct JSOwnIndex { JSValue value; JSObject *getter, *setter; } JSOwnIndex;
bool js_own_index(JSGlobalObject *ctx, JSObject *p, uint32_t index, JSOwnIndex *out);

bool js_collection_find(JSGlobalObject *ctx, JSObject *collection, JSValue key, JSValue *value);
/// Lies on the stack: the collector finds the storage there.
typedef struct JSCollectionWalk { JSGlobalObject *ctx; struct JSCellButterfly *storage; uint32_t entry; bool is_map; JSValue key, value; } JSCollectionWalk;
void js_collection_walk_begin(JSGlobalObject *ctx, JSCollectionWalk *walk, JSObject *collection);
bool js_collection_walk_next(JSCollectionWalk *walk);
void js_collection_walk_end(JSCollectionWalk *walk);
void js_collection_remove(JSGlobalObject *ctx, JSObject *collection, JSValue key);
JSValue js_collection_copy(JSGlobalObject *ctx, JSObject *collection);
size_t js_collection_bytes(const JSObject *collection);
JSValue js_collection_of_iterator(JSObject *iterator, JSIteratorKindEnum *kind);
bool js_collection_iterator_next(JSGlobalObject *ctx, JSObject *iterator, JSValue *key, JSValue *value);
bool js_collection_walk_ahead(JSGlobalObject *ctx, JSCollectionWalk *walk, JSObject *iterator);

int js_script_function_kind(JSValue v);
JSValue js_bound_target(const JSObject *function);
size_t js_bound_size(const JSObject *function);
JSValue js_bound_new(JSGlobalObject *ctx, JSValue target, JSValue receiver, int argc, const JSValue *argv, double length, JSValue name);

JSObject *js_proxy_parts(const JSObject *proxy, JSObject **handler);

size_t js_buffer_size(void), js_view_size(void);
uint32_t js_class_count(const VM *vm);
bool js_stack_is_low(VM *vm);

struct JSCFunctionListEntry;
bool js_replace_library_function(JSGlobalObject *ctx, JSObject *p, JSAtom name, const struct JSCFunctionListEntry *entry, const void *expected);
JSAtom js_export_local_name(const struct JSModuleDef *definition, const struct JSExportEntry *exported);
/// A proxy passes a private name of the host on to its target if `reaches` says so, and keeps every other one for itself. Today's core has methods of the host in front of the proxy's instead.
void js_proxy_let_names_through(VM *vm, bool (*reaches)(JSGlobalObject *ctx, JSAtom name));
_Noreturn void core_door(const char *name);
#endif
