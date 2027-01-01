/// Reads and writes with a base of any kind: JSValue_get and JSValue_put of inline_cache.h, the first with names that are indexes as well. From our own description (E4) and what
/// JS_GetPropertyInternal and JS_SetPropertyInternal of quickjs-ng do; JSCJSValue.h and JSObject.* (LGPL) were not read.
///
/// JSValue_get: ValueException, and an exception, or the value; a getter runs. `slot` may be NULL and is made anew by the call. The length and the letters of a text come in a slot without a base that
/// cannot be cached by its offset.
/// JSValue_put: true if the write was taken. False: it was refused; in strict code (slot->isStrictMode) and for undefined and null an exception is there. `slot` NULL: sloppy code.
/// A write to a letter of a text begins at String.prototype, as in the stock bun and in quickjs-ng: a setter there runs, although the letter itself is read-only.
#ifndef LOKMA_JS_VALUE_PROPERTIES_H
#define LOKMA_JS_VALUE_PROPERTIES_H
#include "JSObjectProperties.h"

/// Whether the class of an object of this type may answer for the name by itself in a write (OverridesPut), so that no condition about the name says enough. True when in doubt. Any thread.
bool JSObject_mightBeSpecialProperty(VM *vm, uint8_t type, JSAtom name);

/// Asked of the library: `base` is undefined or null; and a write that was refused in strict code. The texts are those of quickjs-ng and of the host.
void JSGlobalObject_throwNotAnObject(JSGlobalObject *ctx, JSValue base, JSAtom name);
void JSGlobalObject_throwPropertyRefusal(JSGlobalObject *ctx, PropertyRefusal refusal, JSValue base, JSAtom name);
/// Asked of the texts: the text of one letter; `index` is below the length.
JSValue JSString_getIndex(JSGlobalObject *ctx, JSString *s, uint32_t index);
#endif
