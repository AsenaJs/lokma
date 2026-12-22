import * as b from "../codegen/bindgen-lib.ts";

export default b.module({ rustPath: "crate::process" });

/** What `process` keeps for native code, one of each realm. Script never gets it. */
export const ProcessState = b.class({
  rustPath: "crate::process::ProcessState",
  internalFields: {
    emit: b.callable,
    listenerCount: b.callable,
    nextTick: b.object,
    cachedCwd: b.string.local,
    onWarning: b.callable,
    uncaughtExceptionCaptureCallback: b.any,
    runsWhenProcessExits: b.callable,
    /** By number: the async context that the first listener of a signal was added in. */
    contextsOfSignals: b.object,
    /** Pairs: a message, and the descriptor that came with it or `undefined`. */
    heldChannelMessages: b.jsArray,
  },
  proto: {},
});

const js = { capability: "js", throws: true } as const;

/** `process.emitWarning(warning, type, code, ctor)` */
export const emitWarning = b.fn({
  args: { warning: b.any, type: b.any, code: b.any, ctor: b.any },
  rustPath: "crate::process::emit_warning",
  ...js,
});

/** What `emitWarning()` queues: `process.emit("warning", warning)`. */
export const emitWarningEvent = b.fn({
  export: "Bun__Process__emitWarningEvent",
  args: { warning: b.any },
  ...js,
});

/** What it queues under `--throw-deprecation`. */
export const throwWarning = b.fn({
  export: "Bun__Process__throwWarning",
  args: { warning: b.any },
  returns: b.any,
  ...js,
});

/** The listener of 'warning' that `process` starts with. It prints. */
export const defaultOnWarning = b.fn({
  export: "Bun__Process__defaultOnWarning",
  args: { warning: b.any },
  returns: b.any,
  passThis: true,
  ...js,
});

/** `process.emit(event, value)`, with whatever `emit` the program has stored there */
export const emitThroughScript = b.fn({
  export: "Bun__Process__emitThroughScript",
  args: { event: b.any, value: b.any },
  returns: b.any,
  ...js,
});

/** The queue calls it between the ticks. */
export const drainMicrotasks = b.fn({ export: "Bun__Process__drainMicrotasks", capability: "js" });

/** `process.nextTick` of a realm that is not the default one of its thread: the default one runs the ticks. */
export const nextTickInDefaultRealm = b.fn({
  export: "Bun__Process__nextTickInDefaultRealm",
  args: { callbackAndArguments: b.any.variadic },
  ...js,
});

export const setUncaughtExceptionCaptureCallback = b.fn({ args: { fn: b.any }, ...js });
export const hasUncaughtExceptionCaptureCallback = b.fn({ returns: b.bool, capability: "heap" });

/** `process._fatalException(error, fromPromise)`: whether a handler took the error */
export const fatalException = b.fn({
  args: { error: b.any, fromPromise: b.bool.loose },
  returns: b.bool,
  capability: "js",
});

export const exit = b.fn({ args: { code: b.any }, ...js });
export const reallyExit = b.fn({ args: { code: b.any }, capability: "js" });

export const ref = b.fn({ args: { target: b.any }, ...js });
export const unref = b.fn({ args: { target: b.any }, ...js });
export const openStdin = b.fn({ returns: b.any, ...js });

/** `function` runs in front of the listeners of 'exit', and where none run. Not an object: nothing runs any more. */
export const runWhenProcessExits = b.fn({ args: { function: b.any }, capability: "heap" });
