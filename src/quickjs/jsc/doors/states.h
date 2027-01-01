#ifndef LOKMA_DOORS_STATES_H
#define LOKMA_DOORS_STATES_H
#include "heap.h"
JSValue js_new_with_state(JSContext *ctx, int class_id, size_t size, void **state);
void js_state_ready(JSValueConst object, void *state);
void *js_state_of(JSContext *ctx, JSValueConst object, int class_id);
int js_state_reserve(JSContext *ctx, JSObject *owner, WriteBarrier **row, int *size, int count);
void js_state_move(WriteBarrier *to, const WriteBarrier *from, size_t count);
void js_state_forget(JSContext *ctx, WriteBarrier **row);
#endif
