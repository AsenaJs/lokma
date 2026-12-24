/// When the file of a forgotten `FileHandle` is closed and `ERR_INVALID_STATE` thrown. A handle dies here with its last reference, in
/// Bun and Node at a collection, which a short program does not reach. So what follows its death waits for the next collection.
/// That can take long here: it also comes after one to two seconds, as the stock Bun collects once a program is idle. When so
/// many wait that two thirds of the limit of open files are used, the oldest are closed before, and only the error goes on waiting.
type Forgotten = { fd: number; path: string | undefined };
type Report = (handle: Forgotten) => void;

/// The native one: neither fake timers nor a program that has replaced the global see it.
const setInterval = $newCppFunction("node/NodeTimers.cpp", "functionSetInterval", 2) as typeof globalThis.setInterval;

const kTurn = 1000;
const kMostOpen = 8192;
const kOpenBeforeTheLimitIsRead = 16;

let young: Forgotten[] = [];
let old: Forgotten[] = [];
let open: Forgotten[] = [];
let report: Report;
let isReporting = false;
let isWatching = false;
let mostOpen = 0;
let timer: NodeJS.Timeout | undefined;
let collections: FinalizationRegistry<undefined> | undefined;

/// The number stays for the text of the error, as a text: another file can have it by then, and `closeSync()` refuses a text.
function markClosed(handle: Forgotten) {
  handle.fd = `${handle.fd}` as unknown as number;
}

function isOpen(handle: Forgotten) {
  return typeof handle.fd === "number";
}

function reportOld() {
  const gone = old;
  old = young;
  young = [];
  isReporting = true;
  try {
    for (let i = 0; i < gone.length; i++) {
      report(gone[i]);
      markClosed(gone[i]);
    }
  } finally {
    isReporting = false;
  }
}

function closeOldest() {
  const count = (open.length >> 3) + 1;
  const { closeSync } = require("node:fs");
  for (let i = 0; i < count; i++) {
    const handle = open[i];
    if (!isOpen(handle)) continue;
    try {
      closeSync(handle.fd);
    } catch {}
    markClosed(handle);
  }
  open = open.slice(count);
}

function onCollection() {
  isWatching = false;
  reportOld();
  reportOld();
  open = [];
  stopTimer();
}

function onTimer() {
  reportOld();
  open = open.filter(isOpen);
  if (old.length === 0) stopTimer();
}

function stopTimer() {
  timer?.close();
  timer = undefined;
}

/// A cycle that nothing holds: only a collection ends it.
function watchCollection() {
  isWatching = true;
  const cycle: { self?: object } = {};
  cycle.self = cycle;
  (collections ??= new FinalizationRegistry(onCollection)).register(cycle, undefined);
}

function readMostOpen() {
  let limit: unknown;
  try {
    const report = process.report.getReport() as { userLimits?: { open_files?: { soft?: unknown } } };
    limit = report.userLimits?.open_files?.soft;
  } catch {
    limit = 1024;
  }
  if (typeof limit !== "number") return kMostOpen;
  return Math.min((limit * 2) / 3, kMostOpen);
}

/// Whether `handle` waits. If not, its time has come. `reportHandle` is called for it then, which closes it and throws.
export default function waits(handle: Forgotten, reportHandle: Report) {
  if (isReporting) return false;
  report = reportHandle;
  if (open.length >= kOpenBeforeTheLimitIsRead && open.length >= (mostOpen ||= readMostOpen())) closeOldest();
  young.push(handle);
  open.push(handle);
  if (!isWatching) watchCollection();
  if (timer === undefined) {
    timer = setInterval(onTimer, kTurn);
    timer.unref();
  }
  return true;
}
