import * as b from "../../codegen/bindgen-lib.ts";

export default b.module({ rustPath: "crate::node::node_process" });

/** `process.stdout._handle.setBlocking(blocking)`. Returns 0 or a negative errno. */
export const setStdioBlocking = b.fn({ args: { fd: b.i32, blocking: b.bool }, returns: b.i32 });

const js = { capability: "js", throws: true } as const;

const method = (length: number, rustName?: string) =>
  ({
    args: { args: b.any.variadic },
    returns: b.any,
    invalidThis: "accept",
    length,
    rustName,
    ...js,
  }) as const;

const fromCpp = { returns: b.any, passThis: true, ...js } as const;

export const EventEmitter = b.class({
  rustPath: "crate::node::event_emitter::EventEmitter",
  final: false,
  structSize: 24,
  structForCppSubclass: "for_process",
  configurable: true,
  construct: { passStructure: true, ...js },
  call: { returns: b.self, ...js },
  internalFields: {
    receiver: b.any,
    firstKept: b.any,
    otherKept: b.cell(
      "JSC::JSCellButterfly",
      "JavaScriptCore/JSCellButterfly.h",
      "bindgen::JsHidden<'a, bindgen::Slots<JSValue>>",
    ),
  },
  proto: {
    addListener: method(2),
    on: method(2, "add_listener"),
    once: method(2),
    prependListener: method(2),
    prependOnceListener: method(2),
    removeListener: method(2),
    off: method(2, "remove_listener"),
    removeAllListeners: method(1),
    emit: method(1),
    eventNames: method(0),
    listenerCount: method(1),
    listeners: method(1),
    rawListeners: method(1, "listeners"),
    setMaxListeners: method(1),
    getMaxListeners: method(0),
  },
  static: {
    defaultMaxListeners: { constant: 10, writable: true },
  },
  calledFromCpp: {
    hasListeners: { args: { name: b.byteSpan }, returns: b.bool },
    countListeners: { args: { name: b.byteSpan }, returns: b.u32 },
    installListener: { args: { name: b.byteSpan, listener: b.any }, throws: true, passThis: true, capability: "js" },
    emitNone: { args: { name: b.byteSpan }, ...fromCpp },
    emitOne: { args: { name: b.byteSpan, value: b.any }, ...fromCpp },
    emitTwo: { args: { name: b.byteSpan, first: b.any, second: b.any }, ...fromCpp },
  },
  calledFromRust: {
    didChangeListeners: { args: { name: b.any, isAdded: b.bool }, ...js },
    defineAsEventsOf: { args: { target: b.any }, ...js },
  },
});
