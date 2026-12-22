import * as b from "../../codegen/bindgen-lib.ts";

export default b.module({ rustPath: "crate::node::node_process" });

const js = { capability: "js", throws: true } as const;
const inUsage = (rustName: string) => ({ rustPath: `crate::node::process_usage::${rustName}` });
const inIdentity = (rustName: string) => ({ rustPath: `crate::node::process_identity::${rustName}` });
const inSignals = (rustName: string) => ({ rustPath: `crate::node::process_signals::${rustName}` });

/** `process.stdout._handle.setBlocking(blocking)`. Returns 0 or a negative errno. */
export const setStdioBlocking = b.fn({ args: { fd: b.i32, blocking: b.bool }, returns: b.i32 });

export const cwd = b.fn({ returns: b.any, ...js });
export const chdir = b.fn({ args: { directory: b.any }, returns: b.any, ...js });
export const umask = b.fn({ args: { mask: b.any }, returns: b.u32, ...js });
export const assert = b.fn({ args: { condition: b.bool.loose, message: b.any }, ...js });
export const setSourceMapsEnabled = b.fn({ args: { enabled: b.any }, ...js });

export const uptime = b.fn({ returns: b.f64, capability: "js", ...inUsage("uptime") });
export const hrtime = b.fn({ args: { time: b.any }, returns: b.any, ...js, ...inUsage("hrtime") });
export const hrtimeBigint = b.fn({ returns: b.u64.asBigInt, capability: "js", ...inUsage("hrtime_bigint") });
export const availableMemory = b.fn({ returns: b.f64, ...inUsage("available_memory") });
export const constrainedMemory = b.fn({ returns: b.f64, ...inUsage("constrained_memory") });
export const cpuUsage = b.fn({ args: { prevValue: b.any }, returns: b.any, ...js, ...inUsage("cpu_usage") });
export const threadCpuUsage = b.fn({
  args: { prevValue: b.any },
  returns: b.any,
  ...js,
  ...inUsage("thread_cpu_usage"),
});
export const resourceUsage = b.fn({ returns: b.any, ...js, ...inUsage("resource_usage") });
export const memoryUsage = b.fn({ returns: b.any, ...js, ...inUsage("memory_usage") });
export const memoryUsageRss = b.fn({ returns: b.f64, ...js, ...inUsage("memory_usage_rss") });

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
export const getuid = b.fn({ ...readsId, ...inIdentity("getuid") });
export const geteuid = b.fn({ ...readsId, ...inIdentity("geteuid") });
export const getgid = b.fn({ ...readsId, ...inIdentity("getgid") });
export const getegid = b.fn({ ...readsId, ...inIdentity("getegid") });
export const getgroups = b.fn({ returns: b.any, ...js, ...inIdentity("getgroups") });

const changesId = { args: { id: b.any }, returns: b.i32, ...js } as const;
export const setuid = b.fn({ ...changesId, ...inIdentity("setuid") });
export const seteuid = b.fn({ ...changesId, ...inIdentity("seteuid") });
export const setgid = b.fn({ ...changesId, ...inIdentity("setgid") });
export const setegid = b.fn({ ...changesId, ...inIdentity("setegid") });
export const setgroups = b.fn({ args: { groups: b.any }, returns: b.i32, ...js, ...inIdentity("setgroups") });
export const initgroups = b.fn({
  args: { user: b.any, extraGroup: b.any },
  ...js,
  ...inIdentity("initgroups"),
});
