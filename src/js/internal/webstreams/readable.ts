/** ReadableStream, its default controller and its default reader. */
import type { Codec } from "./transform";
import type { Brand, Linked, QueueWithSizes, Strategy } from "./shared";

const {
  native,
  noop,
  resolvedWith,
  rejectedWith,
  markAsHandled,
  rejectAsHandled,
  rejectedWithAsHandled,
  isPending,
  chain,
  pendingResult,
  reactToAlgorithm,
  reactToStart,
  Queue,
  enqueueValueWithSize,
  dequeueValue,
  resetQueue,
  toUnsignedLongLong,
  callbackMember,
  callStart,
  toStrategy,
  highWaterMarkOf,
  createBrand,
  defineMember,
  defineInterface,
  throwCalledWithoutNew,
  throwIllegalConstructor,
  constructorOf,
  createFrom,
} = require("internal/webstreams/shared") as typeof import("./shared").default;

/** Lets native code find the internal part of a stream without a call. */
const rememberReadableBrand: (sample: object) => void = $newCppFunction(
  "glue/streams_bun.c",
  "streamsRememberReadableBrand",
  1,
);
/** Lets native code make a stream that sleeps, and tells it what stands for one whose bytes it has taken. */
const rememberSleeper: (sample: object, taken: object) => void = $newCppFunction(
  "glue/streams_bun.c",
  "streamsRememberSleeper",
  2,
);

const { react, defer } = native;
const { create, defineProperty } = Object;

export type ReadableState = "readable" | "closed" | "errored";

/** What a reader waits with. One object for each read, with the steps that the standard gives to a read request. */
export interface ReadRequest extends Linked {
  chunk(chunk: any): void;
  close(chunk?: ArrayBufferView): void;
  error(reason: unknown): void;
  /** What the program awaits while this read waits. Every class has it: an inherited one would be of the program. */
  readonly awaited: Promise<unknown> | undefined;
}

/** [[pullAlgorithm]] and [[cancelAlgorithm]] of a controller. */
export interface SourceAlgorithms {
  /** Whether it pulls and cancels another stream. A long chain of those goes on in a microtask before the stack ends. */
  readonly linksAnotherStream: boolean;
  /** Nothing: it has ended already. */
  pull(controller: ReadableController): Promise<unknown> | undefined;
  cancel(reason: unknown): Promise<unknown>;
}

/** What the default controller and the byte controller have in common, and what any other controller has to have. */
export interface ReadableController {
  readonly stream: Readable;
  algorithms: SourceAlgorithms;
  readonly isByteController: boolean;
  /** The object that the program gets. Made when it is first needed. */
  readonly facade: object;
  /** [[PullSteps]] */
  pullSteps(request: ReadRequest): void;
  /** [[CancelSteps]] */
  cancelSteps(reason: unknown): Promise<unknown>;
  /** [[ReleaseSteps]] */
  releaseSteps(): void;
  /** What `controller.error()` does. */
  error(reason: unknown): void;
  /** How many chunks are in the queue. */
  readonly queueLength: number;
  /** A read would end at once, although the stream is readable. */
  readonly refusesReads: boolean;
  /** Moves the whole queue to the end of `chunks`, then closes or pulls. Returns [[queueTotalSize]] of before. */
  drainInto(chunks: unknown[]): number;
}

/** Who has the stream for good. Numbers, because glue/streams_bun.c reads and writes them. */
const enum Taker {
  Nobody = 0,
  /** What consumed it as the body of a request or a response. */
  Body = 1,
  /** A `Readable` of node:stream has its native source. */
  NodeStream = 2,
}

/** The source of a stream that Rust implements. It stays with the stream after it has started. */
export interface NativeSourceOfStream extends LazySource {
  /** The object of the source in Rust. */
  readonly handle: object;
  /** The stream gives strings. */
  readonly isText: boolean;
  readerAttached(): void;
  readerReleased(stream: Readable): void;
}

/** A source that starts when somebody uses the stream for the first time. */
export interface LazySource {
  /** Gives the stream its controller. What it throws goes to the one who used the stream, and errors the stream. */
  start(stream: Readable): void;
  /** The stream is cancelled before anybody used it. */
  cancel(stream: Readable, reason: unknown): Promise<unknown>;
}

const currentAsyncContext = () => $getInternalField($asyncContext, 0);

/**
 * The internal part of a ReadableStream. glue/streams_bun.c reads its fields by their names. A member that the
 * prototype has is one of the object itself only once something else is assigned to it: a stream takes memory for what
 * happens to it.
 */
class Readable {
  declare state: ReadableState;
  declare reader: Reader | undefined;
  declare controller: ReadableController | undefined;
  declare storedError: unknown;
  declare isDisturbed: boolean;
  /** Locked by native code that reads it without a reader. */
  declare isLockedWithoutReader: boolean;
  declare lazySource: LazySource | undefined;
  /** The lazy source failed to start and its first user got the error. `cancel()` succeeds then. */
  declare didLazyStartFail: boolean;
  /** A cancel closes the first of the waiting reads after the others, as Bun does with a direct stream. */
  declare answersFirstReadLast: boolean;
  /** For Request and Response, `BodyFacts` in Rust. Both branches of a tee get them. */
  declare bodyFacts: number;
  /** The native source, started or not. */
  declare native: NativeSourceOfStream | undefined;
  declare taker: Taker;
  /** What the program gave to the constructor, as a number. A native sink that takes the stream starts with it. */
  declare highWaterMark: number | undefined;
  /** Callbacks of the source run in the async context in which the stream was made. */
  declare asyncContext: any;
  /** What `closedPromiseOf` gave out. */
  declare closedPromise: Promise<void> | undefined;
  /** Only the readable side of a stream with a native codec that makes bytes has it. */
  declare codec: Codec | undefined;
  static {
    defineMember(this.prototype, "state", "readable");
    defineMember(this.prototype, "reader", undefined);
    defineMember(this.prototype, "controller", undefined);
    defineMember(this.prototype, "storedError", undefined);
    defineMember(this.prototype, "isDisturbed", false);
    defineMember(this.prototype, "isLockedWithoutReader", false);
    defineMember(this.prototype, "lazySource", undefined);
    defineMember(this.prototype, "didLazyStartFail", false);
    defineMember(this.prototype, "answersFirstReadLast", false);
    defineMember(this.prototype, "bodyFacts", 0);
    defineMember(this.prototype, "native", undefined);
    defineMember(this.prototype, "taker", Taker.Nobody);
    defineMember(this.prototype, "highWaterMark", undefined);
    defineMember(this.prototype, "asyncContext", undefined);
    defineMember(this.prototype, "closedPromise", undefined);
    defineMember(this.prototype, "codec", undefined);
  }
  #facade: object | undefined;

  constructor(facade?: object) {
    this.#facade = facade;
    if (facade !== undefined) readableBrand.attach(facade, this);
    const asyncContext = currentAsyncContext();
    if (asyncContext !== undefined) this.asyncContext = asyncContext;
  }

  get facade(): object {
    let facade = this.#facade;
    if (facade === undefined) {
      facade = this.#facade = create(readableStreamPrototype) as object;
      readableBrand.attach(facade, this);
    }
    return facade;
  }

  /** Whether the internal part of a public object is one of these, or else what native code has put in its place. */
  static isAwake(internal: object): internal is Readable {
    return #facade in internal;
  }

  /**
   * A stream of the bytes of a body sleeps until something in JavaScript wants to know more of it: native code has made
   * the public object alone, with the object of the source in place of the internal part. If native code has taken the
   * bytes since, `takenSleeper` stands there. No async context was there when it was made.
   */
  static awaken(facade: object, sleeper: object): Readable {
    const stream = new Readable();
    if (stream.asyncContext !== undefined) stream.asyncContext = undefined;
    if (sleeper === takenSleeper) {
      takeAsBody(stream);
      stream.state = "closed";
    } else {
      const { attachSource } = require("internal/webstreams/native") as typeof import("./native").default;
      attachSource(stream, sleeper, false);
      stream.bodyFacts = bodyFactsOf(sleeper);
    }
    stream.#facade = facade;
    facadeBrand.replace(facade, stream);
    return stream;
  }
}

const takenSleeper = {};
const bodyFactsOf: (source: object) => number = $newCppFunction("glue/streams_bun.c", "streamsBodyFactsOfSource", 1);
const facadeBrand: Brand<object> = createBrand();
const readableBrand: Brand<Readable> = {
  attach: facadeBrand.attach,
  of(value: unknown): Readable | undefined {
    const internal = facadeBrand.of(value);
    return internal === undefined || Readable.isAwake(internal)
      ? internal
      : Readable.awaken(value as object, internal);
  },
  replace: facadeBrand.replace,
};
{
  const sample = {};
  facadeBrand.attach(sample, sample);
  rememberReadableBrand(sample);
}
const defaultReaderBrand: Brand<DefaultReader> = createBrand();
const defaultControllerBrand: Brand<DefaultController> = createBrand();

function callInContext(stream: Readable, method: Function, self: unknown, argument: unknown): unknown {
  const before = currentAsyncContext();
  $putInternalField($asyncContext, 0, stream.asyncContext);
  try {
    return method.$call(self, argument);
  } finally {
    $putInternalField($asyncContext, 0, before);
  }
}

const nothingToRead: SourceAlgorithms = {
  linksAnotherStream: false,
  pull: () => undefined,
  cancel: () => resolvedWith(undefined),
};

/** The underlying source that a program gave to the constructor. */
class ScriptSource implements SourceAlgorithms {
  readonly #stream: Readable;
  readonly #source: unknown;
  readonly #pull: Function | undefined;
  readonly #cancel: Function | undefined;

  constructor(stream: Readable, source: unknown, pull: Function | undefined, cancel: Function | undefined) {
    this.#stream = stream;
    this.#source = source;
    this.#pull = pull;
    this.#cancel = cancel;
  }

  declare linksAnotherStream: boolean;
  static {
    defineMember(this.prototype, "linksAnotherStream", false);
  }

  pull(controller: ReadableController): Promise<unknown> | undefined {
    if (this.#pull === undefined) return undefined;
    try {
      return pendingResult(callInContext(this.#stream, this.#pull, this.#source, controller.facade));
    } catch (error) {
      return rejectedWith(error);
    }
  }

  cancel(reason: unknown): Promise<unknown> {
    if (this.#cancel === undefined) return resolvedWith(undefined);
    try {
      return resolvedWith(callInContext(this.#stream, this.#cancel, this.#source, reason));
    } catch (error) {
      return rejectedWith(error);
    }
  }
}

const isTaken = (stream: Readable): boolean => stream.taker !== Taker.Nobody;

/** IsReadableStreamLocked */
const isLocked = (stream: Readable): boolean =>
  stream.reader !== undefined || stream.isLockedWithoutReader || isTaken(stream);

/** Closes a stream that may have ended already. */
function closeIfReadable(stream: Readable): void {
  if (stream.state === "readable") closeStream(stream);
}

/** Nothing has started or locked the native source: every byte is behind its handle, none is in a queue. */
const hasPendingNativeSource = (stream: Readable): boolean =>
  stream.native !== undefined &&
  stream.lazySource === stream.native &&
  stream.state === "readable" &&
  !isLocked(stream);

/** The stream is the body of something that reads it now. It stays disturbed and locked, also once the reader is gone. */
function takeAsBody(stream: Readable): void {
  stream.isDisturbed = true;
  stream.taker = Taker.Body;
}

/** ReadableStreamGetNumReadRequests. A reader that was released in the meantime has none. */
function readRequestCount({ reader }: Readable): number {
  return reader !== undefined && !reader.isBYOB ? reader.length : 0;
}

/** ReadableStreamGetNumReadIntoRequests */
function readIntoRequestCount({ reader }: Readable): number {
  return reader !== undefined && reader.isBYOB ? reader.length : 0;
}

/** ReadableStreamFulfillReadRequest and ReadableStreamFulfillReadIntoRequest */
function fulfillRequest({ reader }: Readable, isBYOB: boolean, chunk: unknown, isDone: boolean): void {
  if (reader === undefined || reader.isBYOB !== isBYOB || reader.length === 0) return;
  const request = reader.shift();
  if (isDone) request.close(chunk as ArrayBufferView);
  else request.chunk(chunk);
}

/** No callback of the source runs from here on. */
function forgetSource(stream: Readable): void {
  stream.asyncContext = undefined;
}

/** ReadableStreamClose */
function closeStream(stream: Readable): void {
  stream.state = "closed";
  if (stream.closedPromise !== undefined) $resolvePromise(stream.closedPromise, undefined);
  const { reader } = stream;
  if (reader === undefined) return;
  if (reader.madeClosedPromise !== undefined) $resolvePromise(reader.madeClosedPromise, undefined);
  if (!reader.isBYOB) closeRequests(reader);
}

function closeRequests(reader: Reader): void {
  const requests = reader.takeAll();
  while (requests.length > 0) requests.shift().close();
}

/** ReadableStreamDefaultReaderErrorReadRequests and ReadableStreamBYOBReaderErrorReadIntoRequests */
function errorRequests(reader: Reader, reason: unknown): void {
  const requests = reader.takeAll();
  while (requests.length > 0) requests.shift().error(reason);
}

/** ReadableStreamError. A source that has not started yet is dropped: no method of it is called. */
function failStream(stream: Readable, reason: unknown): void {
  stream.state = "errored";
  stream.storedError = reason;
  stream.lazySource = undefined;
  forgetSource(stream);
  if (stream.closedPromise !== undefined) rejectAsHandled(stream.closedPromise, reason);
  const { reader } = stream;
  if (reader === undefined) return;
  const { madeClosedPromise } = reader;
  const awaited = reader.first?.awaited ?? madeClosedPromise;
  if (awaited !== undefined) native.attachAsyncStack(reason, awaited);
  if (madeClosedPromise !== undefined) rejectAsHandled(madeClosedPromise, reason);
  errorRequests(reader, reason);
}

/** What `controller.error(reason)` does, also for a stream that has no controller yet. */
function errorStream(stream: Readable, reason: unknown): void {
  if (stream.state !== "readable") return;
  if (stream.controller === undefined) failStream(stream, reason);
  else stream.controller.error(reason);
}

/** ReadableStreamCancel */
function cancelStream(stream: Readable, reason: unknown): Promise<unknown> {
  stream.isDisturbed = true;
  if (stream.state === "closed") return resolvedWith(undefined);
  if (stream.state === "errored") {
    return stream.didLazyStartFail ? resolvedWith(undefined) : rejectedWith(stream.storedError);
  }
  const { reader, controller, lazySource } = stream;
  if (stream.answersFirstReadLast && reader !== undefined && readRequestCount(stream) > 1) {
    reader.push(reader.shift()!);
  }
  closeStream(stream);
  if (reader !== undefined && reader.isBYOB) closeRequests(reader);
  stream.lazySource = undefined;
  const cancelled =
    controller !== undefined
      ? controller.cancelSteps(reason)
      : lazySource !== undefined
        ? lazySource.cancel(stream, reason)
        : resolvedWith(undefined);
  forgetSource(stream);
  return chain(cancelled, noop);
}

/**
 * ReadableStreamCancel in a microtask, because the stack of the one who asked was too deep. An error that came later
 * does not reject it.
 */
function cancelStreamLater(stream: Readable, reason: unknown): Promise<unknown> {
  if (stream.state !== "errored") return cancelStream(stream, reason);
  stream.isDisturbed = true;
  return resolvedWith(undefined);
}

/** Whoever wants to read calls this first. It throws what the source throws. */
function startLazySource(stream: Readable): void {
  const { lazySource } = stream;
  if (lazySource === undefined || stream.isLockedWithoutReader || isTaken(stream)) return;
  stream.lazySource = undefined;
  try {
    lazySource.start(stream);
  } catch (error) {
    errorStream(stream, error);
    stream.didLazyStartFail = true;
    throw error;
  }
}

/** For a reader that learns of the failure from the stream. */
function startLazySourceOrError(stream: Readable): void {
  try {
    startLazySource(stream);
  } catch {}
}

/** The promise behind `$webStreamClosedPromise`: it settles with the stream and locks nothing. */
function closedPromiseOf(stream: Readable): Promise<void> {
  return (stream.closedPromise ??= endOf(stream));
}

/** A promise for how `stream` ends, which locks nothing. */
function endOf(stream: Readable): Promise<void> {
  return stream.state === "readable"
    ? $newPromise<void>()
    : stream.state === "closed"
      ? resolvedWith(undefined)
      : rejectedWithAsHandled(stream.storedError);
}

/** ReadableStreamGenericReader. It is the queue of its read requests. */
class Reader extends Queue<ReadRequest> {
  stream: Readable | undefined;
  declare readonly isBYOB: boolean;
  /** [[closedPromise]], made when it is first asked for. */
  declare madeClosedPromise: Promise<void> | undefined;
  static {
    defineMember(this.prototype, "madeClosedPromise", undefined);
  }

  /** ReadableStreamReaderGenericInitialize */
  constructor(stream: Readable) {
    if (isLocked(stream)) throw $ERR_INVALID_STATE_TypeError("ReadableStream is locked");
    super();
    this.stream = stream;
    stream.reader = this;
  }

  get closedPromise(): Promise<void> {
    return (this.madeClosedPromise ??= endOf(this.stream!));
  }

  /** ReadableStreamReaderGenericCancel */
  cancel(reason: unknown): Promise<unknown> {
    return cancelStream(this.stream!, reason);
  }

  /** ReadableStreamDefaultReaderRelease and ReadableStreamBYOBReaderRelease */
  release(): void {
    const stream = this.stream!;
    const error = $ERR_INVALID_STATE_TypeError("Reader released");
    stream.native?.readerReleased(stream);
    const { madeClosedPromise } = this;
    if (stream.state === "readable" && madeClosedPromise !== undefined) rejectAsHandled(madeClosedPromise, error);
    else this.madeClosedPromise = rejectedWithAsHandled(error);
    stream.controller?.releaseSteps();
    stream.reader = undefined;
    this.stream = undefined;
    if (this.length > 0) errorRequests(this, $ERR_INVALID_STATE_TypeError("Releasing reader"));
  }
}

/** The internal part of a ReadableStreamDefaultReader. */
class DefaultReader extends Reader {
  /** The pump of `sink.ts` that reads with this reader. While its sink is full nothing else holds it. */
  declare pipeOperation: object | undefined;
  declare readonly isBYOB: false;
  static {
    defineMember(this.prototype, "pipeOperation", undefined);
    defineMember(this.prototype, "isBYOB", false);
  }

  constructor(stream: Readable) {
    super(stream);
    stream.native?.readerAttached();
  }

  /** ReadableStreamDefaultReaderRead */
  read(request: ReadRequest): void {
    const stream = this.stream!;
    stream.isDisturbed = true;
    if (stream.state === "closed") request.close();
    else if (stream.state === "errored") request.error(stream.storedError);
    else if (stream.controller === undefined) this.push(request);
    else stream.controller.pullSteps(request);
  }

  /** The next chunk is in the queue of a default controller and nobody waits before us: no read request is needed. */
  canTake(): boolean {
    const { stream } = this;
    return (
      stream !== undefined &&
      stream.state === "readable" &&
      this.length === 0 &&
      stream.controller !== undefined &&
      !stream.controller.isByteController &&
      stream.controller.queueLength > 0
    );
  }

  /** Only after `canTake()`. */
  take(): unknown {
    const stream = this.stream!;
    stream.isDisturbed = true;
    return (stream.controller as DefaultController).dequeue();
  }

  /** `reader.readMany()`: everything that is queued, at once if there is something. */
  readMany(): ReadManyResult | Promise<ReadManyResult> {
    const { stream } = this;
    if (stream === undefined) throw $ERR_INVALID_STATE_TypeError("The reader is not attached to a stream");
    stream.isDisturbed = true;
    if (stream.state === "errored") throw stream.storedError;
    const { controller } = stream;
    if (controller !== undefined && controller.queueLength > 0) return takeQueue(controller, []);
    if (stream.state === "closed" || controller?.refusesReads) return { value: [], size: 0, done: true };
    if (controller === undefined) throw $ERR_INVALID_STATE_TypeError("This ReadableStream has no controller");
    const promise = $newPromise<any>();
    const request = new ManyRequest(promise);
    controller.pullSteps(request);
    return (request.result = chain(promise, (result: IteratorResult<unknown>) => {
      if (!$isObject(result)) return { value: [], size: 0, done: true };
      const { done, value } = result;
      if (done) return { value: value ? [value] : [], size: 0, done: true };
      const current = this.stream?.controller;
      return current === undefined ? { value: [value], size: 1, done: false } : takeQueue(current, [value]);
    }));
  }
}

export interface ReadManyResult {
  value: unknown[];
  size: number;
  done: boolean;
}

function takeQueue(controller: ReadableController, value: unknown[]): ReadManyResult {
  const size = controller.drainInto(value);
  return { value, size, done: false };
}

/** The read request behind a promise that a program waits for. */
class PromiseRequest implements ReadRequest {
  next: ReadRequest | undefined = undefined;
  readonly #promise: Promise<any>;

  constructor(promise: Promise<any>) {
    this.#promise = promise;
  }

  get awaited(): Promise<any> | undefined {
    return this.#promise;
  }

  chunk(value: unknown): void {
    $resolvePromise(this.#promise, { value, done: false });
  }

  close(value?: ArrayBufferView): void {
    $resolvePromise(this.#promise, { value, done: true });
  }

  error(reason: unknown): void {
    $rejectPromise(this.#promise, reason);
  }
}

/** The read of `readMany()`, whose program waits for `result`. */
class ManyRequest extends PromiseRequest {
  result: Promise<ReadManyResult> | undefined = undefined;

  get awaited(): Promise<ReadManyResult> | undefined {
    return this.result;
  }
}

/** The internal part of a ReadableStreamDefaultController. */
class DefaultController extends Queue<any> implements ReadableController, QueueWithSizes {
  readonly stream: Readable;
  algorithms: SourceAlgorithms;
  declare sizeAlgorithm: Strategy["size"];
  readonly highWaterMark: number;
  declare queueTotalSize: number;
  declare isStarted: boolean;
  declare isCloseRequested: boolean;
  declare isPulling: boolean;
  declare pullsAgain: boolean;
  declare readonly isByteController: false;
  declare readonly refusesReads: false;
  #facade: object | undefined;

  static {
    defineMember(this.prototype, "sizeAlgorithm", undefined);
    defineMember(this.prototype, "queueTotalSize", 0);
    defineMember(this.prototype, "isStarted", false);
    defineMember(this.prototype, "isCloseRequested", false);
    defineMember(this.prototype, "isPulling", false);
    defineMember(this.prototype, "pullsAgain", false);
    defineMember(this.prototype, "isByteController", false);
    defineMember(this.prototype, "refusesReads", false);
  }

  constructor(stream: Readable, algorithms: SourceAlgorithms, highWaterMark: number, size: Strategy["size"]) {
    super();
    this.stream = stream;
    this.algorithms = algorithms;
    this.highWaterMark = highWaterMark;
    if (size !== undefined) this.sizeAlgorithm = size;
    stream.controller = this;
  }

  get facade(): object {
    let facade = this.#facade;
    if (facade === undefined) {
      facade = this.#facade = create(defaultControllerPrototype) as object;
      defaultControllerBrand.attach(facade, this);
    }
    return facade;
  }

  get queueLength(): number {
    return this.length;
  }

  /** ReadableStreamDefaultControllerGetDesiredSize */
  get desiredSize(): number | null {
    const { state } = this.stream;
    if (state === "errored") return null;
    return state === "closed" ? 0 : this.highWaterMark - this.queueTotalSize;
  }

  /** ReadableStreamDefaultControllerCanCloseOrEnqueue */
  get canCloseOrEnqueue(): boolean {
    return !this.isCloseRequested && this.stream.state === "readable";
  }

  /** ReadableStreamDefaultControllerShouldCallPull. Its opposite is backpressure. */
  get shouldPull(): boolean {
    if (!this.canCloseOrEnqueue || !this.isStarted) return false;
    return readRequestCount(this.stream) > 0 || this.desiredSize! > 0;
  }

  dequeue(): unknown {
    const chunk = dequeueValue(this);
    if (this.isCloseRequested && this.length === 0) {
      this.clearAlgorithms();
      closeStream(this.stream);
    } else {
      pullIfNeeded(this, true);
    }
    return chunk;
  }

  pullSteps(request: ReadRequest): void {
    if (this.length > 0) {
      request.chunk(this.dequeue());
    } else {
      this.stream.reader!.push(request);
      pullIfNeeded(this, true);
    }
  }

  cancelSteps(reason: unknown): Promise<unknown> {
    resetQueue(this);
    const cancelled = this.algorithms.cancel(reason);
    this.clearAlgorithms();
    return cancelled;
  }

  releaseSteps(): void {}

  /** ReadableStreamDefaultControllerClearAlgorithms */
  clearAlgorithms(): void {
    this.algorithms = nothingToRead;
    this.sizeAlgorithm = undefined;
    forgetSource(this.stream);
  }

  /** ReadableStreamDefaultControllerClose */
  close(): void {
    if (!this.canCloseOrEnqueue) return;
    this.isCloseRequested = true;
    if (this.length > 0) return;
    this.clearAlgorithms();
    closeStream(this.stream);
  }

  /** ReadableStreamDefaultControllerEnqueue */
  enqueue(chunk: unknown): void {
    if (!this.canCloseOrEnqueue) return;
    if (readRequestCount(this.stream) > 0) {
      fulfillRequest(this.stream, false, chunk, false);
    } else {
      try {
        const { sizeAlgorithm } = this;
        enqueueValueWithSize(this, chunk, sizeAlgorithm === undefined ? 1 : +(sizeAlgorithm(chunk) as number));
      } catch (error) {
        this.error(error);
        throw error;
      }
    }
    pullIfNeeded(this, true);
  }

  /** ReadableStreamDefaultControllerError */
  error(reason: unknown): void {
    if (this.stream.state !== "readable") return;
    resetQueue(this);
    this.clearAlgorithms();
    failStream(this.stream, reason);
  }

  drainInto(chunks: unknown[]): number {
    const size = this.queueTotalSize;
    while (this.length > 0) $putByValDirect(chunks, chunks.length, this.shift().value);
    resetQueue(this);
    afterDrain(this, size);
    return size;
  }
}

export interface PullingController extends ReadableController {
  readonly highWaterMark: number;
  isStarted: boolean;
  readonly isCloseRequested: boolean;
  isPulling: boolean;
  pullsAgain: boolean;
  readonly shouldPull: boolean;
}

/** Whether to pull goes by what was in the queue: with a full batch the next pull waits for the next read. */
function afterDrain(controller: PullingController, size: number): void {
  const { stream } = controller;
  if (stream.state === "closed") return;
  if (controller.isCloseRequested) {
    if (stream.state === "readable") closeStream(stream);
  } else if (controller.highWaterMark - size > 0) {
    pullIfNeeded(controller, true);
  }
}

function pullEnded(controller: PullingController): void {
  controller.isPulling = false;
  if (!controller.pullsAgain) return;
  controller.pullsAgain = false;
  pullIfNeeded(controller, false);
}

function controllerFailed(controller: ReadableController, reason: unknown): void {
  controller.error(reason);
}

function controllerStarted(controller: PullingController): void {
  controller.isStarted = true;
  pullIfNeeded(controller, true);
}

/** ReadableStreamDefaultControllerCallPullIfNeeded and ReadableByteStreamControllerCallPullIfNeeded */
function pullIfNeeded(controller: PullingController, mayDefer: boolean): void {
  if (!controller.shouldPull) return;
  if (controller.isPulling) {
    controller.pullsAgain = true;
    return;
  }
  controller.isPulling = true;
  if (mayDefer && controller.algorithms.linksAnotherStream && native.isStackLow()) {
    controller.pullsAgain = true;
    defer(pullEnded, controller);
    return;
  }
  reactToAlgorithm(controller.algorithms.pull(controller), pullEnded, controllerFailed, controller);
}

/** CreateReadableStream */
function createStream(
  algorithms: SourceAlgorithms,
  startResult: unknown,
  highWaterMark = 1,
  size?: Strategy["size"],
): Readable {
  const stream = new Readable();
  const controller = new DefaultController(stream, algorithms, highWaterMark, size);
  reactToStart(startResult, controllerStarted, controllerFailed, controller);
  return stream;
}

/** AcquireReadableStreamDefaultReader */
const acquireReader = (stream: Readable): DefaultReader => new DefaultReader(stream);

/** ReadableStream.prototype.tee and `clone()` of a Request or a Response. */
function teeStream(stream: Readable, isBodyClone: boolean): [Readable, Readable] {
  startLazySource(stream);
  const { teeDefault, teeBytes } = require("internal/webstreams/tee") as typeof import("./tee").default;
  const branches = stream.controller?.isByteController ? teeBytes(stream) : teeDefault(stream);
  const facts = isBodyClone ? stream.bodyFacts : stream.bodyFacts & ~2;
  branches[0].bodyFacts = facts;
  branches[1].bodyFacts = facts;
  return branches;
}

export interface UnderlyingSource {
  readonly object: any;
  readonly autoAllocateChunkSize: number | undefined;
  readonly cancel: Function | undefined;
  readonly pull: Function | undefined;
  readonly start: Function | undefined;
  readonly type: "bytes" | "direct" | undefined;
}

/** Converts an UnderlyingSource, in the order of the alphabet. */
function toUnderlyingSource(source: any): UnderlyingSource {
  const owner = "underlying source";
  const chunkSize = source.autoAllocateChunkSize;
  const autoAllocateChunkSize = chunkSize === undefined ? undefined : toUnsignedLongLong(chunkSize);
  const cancel = callbackMember(source, "cancel", owner);
  const pull = callbackMember(source, "pull", owner);
  const start = callbackMember(source, "start", owner);
  let { type } = source;
  if (type !== undefined && (type = `${type}`) !== "bytes" && type !== "direct") {
    $throwTypeError(`'${type}' is not a valid underlying source 'type'; expected "bytes", "direct", or undefined`);
  }
  return { object: source, autoAllocateChunkSize, cancel, pull, start, type };
}

const ReadableStream = constructorOf(function ReadableStream(
  this: Function | undefined,
  underlyingSource: any = undefined,
  strategy: any = undefined,
) {
  if (this === undefined) throwCalledWithoutNew("ReadableStream");
  if (underlyingSource !== undefined && !$isObject(underlyingSource)) {
    $throwTypeError("ReadableStream constructor takes an object as first argument");
  }
  const converted = toStrategy(strategy, "ReadableStream constructor takes an object as second argument, if any");
  const object = createFrom(this, readableStreamPrototype);
  const source = underlyingSource === undefined ? undefined : toUnderlyingSource(underlyingSource);
  const stream = new Readable(object);
  if (converted.highWaterMark !== undefined) stream.highWaterMark = converted.highWaterMark;
  if (source?.type === "direct") {
    const { DirectSource } = require("internal/webstreams/direct") as typeof import("./direct").default;
    const close = callbackMember(source.object, "close", "underlying source");
    stream.lazySource = new DirectSource(source.object, source.pull, source.cancel, close);
    return object;
  }
  let controller: PullingController;
  if (source?.type === "bytes") {
    if (converted.size !== undefined) {
      $throwRangeError("The queuing strategy of a readable byte stream cannot have a size function");
    }
    const { ByteController } = require("internal/webstreams/bytes") as typeof import("./bytes").default;
    const highWaterMark = highWaterMarkOf(converted, 0);
    if (source.autoAllocateChunkSize === 0) $throwTypeError("autoAllocateChunkSize must be greater than 0");
    controller = new ByteController(stream, algorithmsOf(stream, source), highWaterMark, source.autoAllocateChunkSize);
  } else {
    const highWaterMark = highWaterMarkOf(converted, 1);
    controller = new DefaultController(stream, algorithmsOf(stream, source), highWaterMark, converted.size);
  }
  const started = callStart(source, controller);
  reactToStart(started, controllerStarted, controllerFailed, controller);
  return object;
});

function algorithmsOf(stream: Readable, source: UnderlyingSource | undefined): SourceAlgorithms {
  return source === undefined || (source.pull === undefined && source.cancel === undefined)
    ? nothingToRead
    : new ScriptSource(stream, source.object, source.pull, source.cancel);
}

interface PipeOptions {
  readonly preventAbort: boolean;
  readonly preventCancel: boolean;
  readonly preventClose: boolean;
  readonly signal: AbortSignal | undefined;
}

/** Converts StreamPipeOptions, in the order of the alphabet. */
function toPipeOptions(options: any): PipeOptions {
  if (options == null) return { preventAbort: false, preventCancel: false, preventClose: false, signal: undefined };
  if (!$isObject(options)) $throwTypeError("The pipe options must be an object");
  const { preventAbort, preventCancel, preventClose, signal } = options as any;
  if (signal !== undefined && !native.isAbortSignal(signal)) {
    $throwTypeError("The pipe options' 'signal' property must be an AbortSignal");
  }
  return { preventAbort: !!preventAbort, preventCancel: !!preventCancel, preventClose: !!preventClose, signal };
}

const writables = () => require("internal/webstreams/writable") as typeof import("./writable").default;
const pipe = (
  source: Readable,
  destination: InstanceType<ReturnType<typeof writables>["Writable"]>,
  options: PipeOptions,
): Promise<void> =>
  (require("internal/webstreams/pipe") as typeof import("./pipe").default)(source, destination, options);

const consumers = () => require("internal/webstreams/consumers") as typeof import("./consumers").default;

function throwIfLocked(source: Readable, destination: { readonly writer: unknown }): void {
  if (isLocked(source)) throw $ERR_INVALID_STATE_TypeError("The ReadableStream is locked");
  if (destination.writer !== undefined) throw $ERR_INVALID_STATE_TypeError("The WritableStream is locked");
}

function toReadable(value: unknown): Readable {
  const stream = readableBrand.of(value);
  if (stream === undefined) throw $ERR_INVALID_THIS("ReadableStream");
  return stream;
}

/** Accessors whose name JavaScriptCore makes of a symbol without looking at its description. */
function defineNodeState(name: string, get: (stream: Readable) => boolean): void {
  const getter = {
    get() {
      const stream = readableBrand.of(this);
      if (stream === undefined) {
        const property = `ReadableStream.nodejs.stream.${name}`;
        $throwTypeError(`The ${property} getter can only be used on instances of ReadableStream`);
      }
      return get(stream);
    },
  }.get;
  defineProperty(getter, "name", { __proto__: null, value: "get ", configurable: true });
  defineProperty(readableStreamPrototype, Symbol.for(`nodejs.stream.${name}`), {
    __proto__: null,
    get: getter,
    configurable: true,
  });
}

const readableStreamPrototype = {
  constructor: ReadableStream,
  get locked(): boolean {
    return isLocked(toReadable(this));
  },
  cancel(reason: unknown = undefined): Promise<unknown> {
    const stream = readableBrand.of(this);
    if (stream === undefined) {
      return rejectedWith($makeTypeError("ReadableStream.prototype.cancel can only be called on a ReadableStream"));
    }
    if (isLocked(stream)) return rejectedWith($ERR_INVALID_STATE_TypeError("ReadableStream is locked"));
    return cancelStream(stream, reason);
  },
  getReader(options: any = undefined): object {
    const stream = toReadable(this);
    if (options != null) {
      if (!$isObject(options)) throw $ERR_INVALID_ARG_TYPE("options", "object", options);
      const { mode } = options as any;
      if (mode !== undefined) {
        if (`${mode}` !== "byob") throw $ERR_INVALID_ARG_VALUE("options.mode", mode);
        const { createBYOBReader } = require("internal/webstreams/bytes") as typeof import("./bytes").default;
        return createBYOBReader(stream);
      }
    }
    startLazySource(stream);
    const facade = create(defaultReaderPrototype) as object;
    defaultReaderBrand.attach(facade, acquireReader(stream));
    return facade;
  },
  pipeThrough(transform: any, options: any = undefined): object {
    const source = toReadable(this);
    if (!$isObject(transform)) {
      $throwTypeError("pipeThrough() expects an object with 'readable' and 'writable' properties");
    }
    const { readable } = transform as any;
    if (readableBrand.of(readable) === undefined) {
      $throwTypeError("The transform's 'readable' property must be a ReadableStream");
    }
    const destination = writables().writableBrand.of((transform as any).writable);
    if (destination === undefined) $throwTypeError("The transform's 'writable' property must be a WritableStream");
    const converted = toPipeOptions(options);
    throwIfLocked(source, destination);
    startLazySource(source);
    markAsHandled(pipe(source, destination, converted));
    return readable;
  },
  pipeTo(destination: unknown, options: any = undefined): Promise<void> {
    const source = readableBrand.of(this);
    if (source === undefined) {
      return rejectedWith($makeTypeError("ReadableStream.prototype.pipeTo can only be called on a ReadableStream"));
    }
    const writable = writables().writableBrand.of(destination);
    if (writable === undefined) {
      return rejectedWith($makeTypeError("ReadableStream.prototype.pipeTo requires a WritableStream destination"));
    }
    try {
      const converted = toPipeOptions(options);
      throwIfLocked(source, writable);
      startLazySourceOrError(source);
      return pipe(source, writable, converted);
    } catch (error) {
      return rejectedWith(error);
    }
  },
  tee(): [object, object] {
    const branches = teeStream(toReadable(this), false);
    return [branches[0].facade, branches[1].facade];
  },
  values(options: any = undefined): object {
    const stream = toReadable(this);
    let preventCancel = false;
    if (options != null) {
      if (!$isObject(options)) $throwTypeError("values() options must be an object");
      preventCancel = !!(options as any).preventCancel;
    }
    startLazySource(stream);
    const { createAsyncIterator } = require("internal/webstreams/iterate") as typeof import("./iterate").default;
    return createAsyncIterator(acquireReader(stream), preventCancel);
  },
  blob(): unknown {
    return consumers().toBlob(toReadable(this));
  },
  bytes(): unknown {
    return consumers().toBytes(toReadable(this));
  },
  json(): unknown {
    return consumers().toJSON(toReadable(this));
  },
  text(): unknown {
    return consumers().toText(toReadable(this));
  },
  /** The object of the native source, for node:stream and node:tty. -1: somebody has taken it. */
  get $bunNativePtr(): unknown {
    const stream = toReadable(this);
    if (isTaken(stream)) return -1;
    const { native: source } = stream;
    return source === undefined || source.isText || stream.state === "errored" ? undefined : source.handle;
  },
};

defineProperty(readableStreamPrototype, Symbol.asyncIterator, {
  __proto__: null,
  value: readableStreamPrototype.values,
  writable: true,
  configurable: true,
});
defineNodeState("readable", stream => stream.state === "readable");
defineNodeState("errored", stream => stream.state === "errored");
defineNodeState("disturbed", stream => stream.isDisturbed);

{
  const sample = create(readableStreamPrototype) as object;
  facadeBrand.attach(sample, takenSleeper);
  rememberSleeper(sample, takenSleeper);
}

defineInterface(ReadableStream, readableStreamPrototype, value => {
  const stream = readableBrand.of(value);
  return (
    stream && {
      locked: isLocked(stream),
      state: stream.state,
      supportsBYOB: stream.controller !== undefined && stream.controller.isByteController,
    }
  );
});

const { from } = {
  from(asyncIterable: unknown): object {
    const { createFromIterable } = require("internal/webstreams/iterate") as typeof import("./iterate").default;
    return createFromIterable(asyncIterable).facade;
  },
};
defineMember(ReadableStream, "from", from);

const ReadableStreamDefaultReader = constructorOf(function ReadableStreamDefaultReader(
  this: Function | undefined,
  stream: unknown,
) {
  if (this === undefined) throwCalledWithoutNew("ReadableStreamDefaultReader");
  const readable = readableBrand.of(stream);
  if (readable === undefined) {
    $throwTypeError("ReadableStreamDefaultReader constructor requires a ReadableStream as its first argument");
  }
  const object = createFrom(this, defaultReaderPrototype);
  startLazySource(readable);
  defaultReaderBrand.attach(object, acquireReader(readable));
  return object;
});

const defaultReaderPrototype = {
  constructor: ReadableStreamDefaultReader,
  get closed(): Promise<void> {
    const reader = defaultReaderBrand.of(this);
    return reader !== undefined
      ? reader.closedPromise
      : rejectedWith($makeTypeError("The 'closed' getter can only be used on a ReadableStreamDefaultReader"));
  },
  cancel(reason: unknown = undefined): Promise<unknown> {
    const reader = defaultReaderBrand.of(this);
    if (reader === undefined) return rejectedWith(wrongReader("cancel"));
    if (reader.stream === undefined) return rejectedWith(notAttached());
    return reader.cancel(reason);
  },
  read(): Promise<unknown> {
    const reader = defaultReaderBrand.of(this);
    if (reader === undefined) return rejectedWith(wrongReader("read"));
    if (reader.stream === undefined) return rejectedWith(notAttached());
    try {
      if (reader.canTake()) return resolvedWith({ value: reader.take(), done: false });
      const promise = $newPromise();
      reader.read(new PromiseRequest(promise));
      return promise;
    } catch (error) {
      return rejectedWith(error);
    }
  },
  readMany(): ReadManyResult | Promise<ReadManyResult> {
    const reader = defaultReaderBrand.of(this);
    if (reader === undefined) $throwTypeError("ReadableStreamDefaultReader.readMany() should not be called directly");
    return reader.readMany();
  },
  releaseLock(): void {
    const reader = defaultReaderBrand.of(this);
    if (reader === undefined) throw $ERR_INVALID_THIS("ReadableStreamDefaultReader");
    if (reader.stream !== undefined) reader.release();
  },
};

const wrongReader = (method: string) =>
  $makeTypeError(`ReadableStreamDefaultReader.prototype.${method} can only be called on a ReadableStreamDefaultReader`);
const notAttached = () => $ERR_INVALID_STATE_TypeError("The reader is not attached to a stream");

defineInterface(ReadableStreamDefaultReader, defaultReaderPrototype, value => {
  const reader = defaultReaderBrand.of(value);
  return (
    reader && {
      stream: reader.stream?.facade,
      readRequests: reader.length,
      close: reader.closedPromise,
    }
  );
});

function ReadableStreamDefaultController() {
  throwIllegalConstructor();
}

function toDefaultController(value: unknown): DefaultController {
  const controller = defaultControllerBrand.of(value);
  if (controller === undefined) throw $ERR_INVALID_THIS("ReadableStreamDefaultController");
  return controller;
}

function toOpenController(value: unknown): DefaultController {
  const controller = toDefaultController(value);
  if (!controller.canCloseOrEnqueue) throw $ERR_INVALID_STATE_TypeError("Controller is already closed");
  return controller;
}

const defaultControllerPrototype = {
  constructor: ReadableStreamDefaultController,
  get desiredSize(): number | null {
    return toDefaultController(this).desiredSize;
  },
  close(): void {
    toOpenController(this).close();
  },
  enqueue(chunk: unknown = undefined): void {
    toOpenController(this).enqueue(chunk);
  },
  error(reason: unknown = undefined): void {
    toDefaultController(this).error(reason);
  },
};

defineInterface(ReadableStreamDefaultController, defaultControllerPrototype, value =>
  defaultControllerBrand.of(value) === undefined ? undefined : {},
);

export default {
  ReadableStream,
  ReadableStreamDefaultReader,
  ReadableStreamDefaultController,
  Readable,
  Reader,
  DefaultReader,
  DefaultController,
  PromiseRequest,
  nothingToRead,
  readableBrand,
  callInContext,
  isLocked,
  isTaken,
  closeIfReadable,
  hasPendingNativeSource,
  takeAsBody,
  wasTakenAsBody: (stream: Readable): boolean => stream.taker === Taker.Body,
  readRequestCount,
  readIntoRequestCount,
  fulfillRequest,
  forgetSource,
  closeStream,
  failStream,
  errorStream,
  cancelStream,
  cancelStreamLater,
  startLazySource,
  startLazySourceOrError,
  closedPromiseOf,
  afterDrain,
  pullIfNeeded,
  controllerStarted,
  controllerFailed,
  createStream,
  acquireReader,
  teeStream,
  notAttached,
};
