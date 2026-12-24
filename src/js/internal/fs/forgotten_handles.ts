/// When the file of a forgotten `FileHandle` is closed and `ERR_INVALID_STATE` thrown. A handle dies here with its last reference, in
/// Bun and Node at a collection, which a short program does not reach. So what follows its death waits for the next collection.
/// That can take long here: it also comes after one to two seconds, as the stock Bun collects once a program is idle, and
/// when so many files wait that the limit of open files is near.
type Forgotten = { fd: number; path: string | undefined };
type Close = (handle: Forgotten) => void;

const kTurn = 1000;
const kMostWaiting = 8192;
const kWaitingBeforeTheLimitIsRead = 64;

let young: Forgotten[] = [];
let old: Forgotten[] = [];
let close: Close;
let isClosing = false;
let isWatching = false;
let most = 0;
let timer: NodeJS.Timeout | undefined;
let collections: FinalizationRegistry<undefined> | undefined;

function closeOld() {
  const gone = old;
  old = young;
  young = [];
  isClosing = true;
  try {
    for (let i = 0; i < gone.length; i++) close(gone[i]);
  } finally {
    isClosing = false;
  }
}

function onCollection() {
  isWatching = false;
  closeOld();
  closeOld();
  clearTimeout(timer);
  timer = undefined;
}

function onTimer() {
  timer = undefined;
  closeOld();
  if (old.length) startTimer();
}

function startTimer() {
  timer = setTimeout(onTimer, kTurn);
  timer.unref();
}

/// A cycle that nothing holds: only a collection ends it.
function watchCollection() {
  isWatching = true;
  const cycle: { self?: object } = {};
  cycle.self = cycle;
  (collections ??= new FinalizationRegistry(onCollection)).register(cycle, undefined);
}

function readMost() {
  let limit: unknown;
  try {
    const report = process.report.getReport() as { userLimits?: { open_files?: { soft?: unknown } } };
    limit = report.userLimits?.open_files?.soft;
  } catch {
    limit = 1024;
  }
  if (typeof limit !== "number") return kMostWaiting;
  return Math.max(Math.min(limit / 4, kMostWaiting), kWaitingBeforeTheLimitIsRead);
}

/// Whether `handle` waits. If not, its time has come. `closeHandle` is called for it then.
export default function waits(handle: Forgotten, closeHandle: Close) {
  if (isClosing) return false;
  close = closeHandle;
  if (young.length >= kWaitingBeforeTheLimitIsRead / 2 && young.length >= (most ||= readMost()) / 2) closeOld();
  young.push(handle);
  if (!isWatching) watchCollection();
  if (timer === undefined) startTimer();
  return true;
}
