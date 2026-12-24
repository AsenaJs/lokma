import * as b from "../../codegen/bindgen-lib.ts";

export default b.module({ rustPath: "crate::node::node_process" });

const js = { capability: "js", throws: true } as const;
const inUsage = (rustName: string) => ({ rustPath: `crate::node::process_usage::${rustName}` });
const inIdentity = (rustName: string) => ({ rustPath: `crate::node::process_identity::${rustName}` });
const inSignals = (rustName: string) => ({ rustPath: `crate::node::process_signals::${rustName}` });

/** `process.stdout._handle.setBlocking(blocking)`. Returns 0 or a negative errno. */
export const setStdioBlocking = b.fn({ args: { fd: b.i32, blocking: b.bool }, returns: b.i32 });

export const cwd = b.fn({ returns: b.any, ...js });
export const chdir = b.fn({ removable: "ProcessControl", args: { directory: b.any }, returns: b.any, ...js });
export const umask = b.fn({ removable: "ProcessControl", args: { mask: b.any }, returns: b.u32, ...js });
export const assert = b.fn({ removable: "ProcessInformation", args: { condition: b.bool.loose, message: b.any }, ...js });
export const setSourceMapsEnabled = b.fn({ removable: "ProcessInformation", args: { enabled: b.any }, ...js });

export const uptime = b.fn({ removable: "ProcessUsage", returns: b.f64, capability: "js", ...inUsage("uptime") });
export const hrtime = b.fn({ args: { time: b.any }, returns: b.any, ...js, ...inUsage("hrtime") });
export const hrtimeBigint = b.fn({ returns: b.u64.asBigInt, capability: "js", ...inUsage("hrtime_bigint") });
export const availableMemory = b.fn({ removable: "ProcessUsage", returns: b.f64, ...inUsage("available_memory") });
export const constrainedMemory = b.fn({ removable: "ProcessUsage", returns: b.f64, ...inUsage("constrained_memory") });
export const cpuUsage = b.fn({ removable: "ProcessUsage", args: { prevValue: b.any }, returns: b.any, ...js, ...inUsage("cpu_usage") });
export const threadCpuUsage = b.fn({
  removable: "ProcessUsage",
  args: { prevValue: b.any },
  returns: b.any,
  ...js,
  ...inUsage("thread_cpu_usage"),
});
export const resourceUsage = b.fn({ removable: "ProcessUsage", returns: b.any, ...js, ...inUsage("resource_usage") });
export const memoryUsage = b.fn({ removable: "ProcessUsage", returns: b.any, ...js, ...inUsage("memory_usage") });
export const memoryUsageRss = b.fn({ removable: "ProcessUsage", returns: b.f64, ...js, ...inUsage("memory_usage_rss") });

export const abort = b.fn({ ...inSignals("abort") });
export const kill = b.fn({ args: { pid: b.any, signal: b.any }, returns: b.bool, ...js, ...inSignals("kill") });
/** `process._kill(pid, signal)`. Returns 0 or an errno. */
export const reallyKill = b.fn({
  args: { pidAndSignal: b.any.variadic },
  returns: b.i32,
  ...js,
  ...inSignals("really_kill"),
});

/** Returns only by throwing. */
export const execve = b.fn({
  args: { execPath: b.any, args: b.any, env: b.any },
  ...js,
  rustPath: "crate::node::process_execve::execve",
});

const readsId = { returns: b.u32, capability: "heap", throws: true } as const;
export const getuid = b.fn({ removable: "ProcessControl", ...readsId, ...inIdentity("getuid") });
export const geteuid = b.fn({ removable: "ProcessControl", ...readsId, ...inIdentity("geteuid") });
export const getgid = b.fn({ removable: "ProcessControl", ...readsId, ...inIdentity("getgid") });
export const getegid = b.fn({ removable: "ProcessControl", ...readsId, ...inIdentity("getegid") });
export const getgroups = b.fn({ removable: "ProcessControl", returns: b.any, ...js, ...inIdentity("getgroups") });

const changesId = { args: { id: b.any }, returns: b.i32, ...js } as const;
export const setuid = b.fn({ removable: "ProcessControl", ...changesId, ...inIdentity("setuid") });
export const seteuid = b.fn({ removable: "ProcessControl", ...changesId, ...inIdentity("seteuid") });
export const setgid = b.fn({ removable: "ProcessControl", ...changesId, ...inIdentity("setgid") });
export const setegid = b.fn({ removable: "ProcessControl", ...changesId, ...inIdentity("setegid") });
export const setgroups = b.fn({ removable: "ProcessControl", args: { groups: b.any }, returns: b.i32, ...js, ...inIdentity("setgroups") });
export const initgroups = b.fn({
  removable: "ProcessControl",
  args: { user: b.any, extraGroup: b.any },
  ...js,
  ...inIdentity("initgroups"),
});

const method = (length: number, rustName?: string) =>
  ({
    args: { args: b.any.variadic },
    returns: b.any,
    invalidThis: "accept",
    length,
    rustName,
    ...js,
  }) as const;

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
    installListener: { args: { name: b.byteSpan, listener: b.any }, throws: true, passThis: true, capability: "js" },
  },
  calledFromRust: {
    didChangeListeners: { args: { name: b.any, isAdded: b.bool }, ...js },
    defineAsEventsOf: { args: { target: b.any }, ...js },
  },
});
