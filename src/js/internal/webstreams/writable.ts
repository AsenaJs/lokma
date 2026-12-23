/** WritableStream, its default controller and its default writer. */
import type { Codec } from "./transform";
import type { Brand, Linked, QueueWithSizes, Strategy } from "./shared";

const {
  native,
  resolvedWith,
  rejectedWith,
  rejectAsHandled,
  rejectedWithAsHandled,
  isPending,
  pendingResult,
  reactToAlgorithm,
  reactToStart,
  Queue,
  enqueueValueWithSize,
  dequeueValue,
  resetQueue,
  callbackMember,
  callStart,
  toStrategy,
  highWaterMarkOf,
  createBrand,
  defineInterface,
  throwCalledWithoutNew,
  throwIllegalConstructor,
  defineMember,
  constructorOf,
  createFrom,
} = require("internal/webstreams/shared") as typeof import("./shared").default;

const { react } = native;
const { create } = Object;

export type WritableState = "writable" | "erroring" | "errored" | "closed";

/** [[writeAlgorithm]], [[closeAlgorithm]] and [[abortAlgorithm]] of a controller. */
export interface SinkAlgorithms {
  /** Nothing: it has ended already. */
  write(chunk: unknown, controller: WritableController): Promise<unknown> | undefined;
  /** Nothing: it has ended already. */
  close(): Promise<unknown> | undefined;
  abort(reason: unknown): Promise<unknown>;
}

/** An entry of [[writeRequests]]. */
class WriteRequest implements Linked {
  next: WriteRequest | undefined = undefined;
  readonly promise = $newPromise<void>();
}

/** [[pendingAbortRequest]] */
interface AbortRequest {
  readonly promise: Promise<void>;
  readonly reason: unknown;
  readonly wasAlreadyErroring: boolean;
}

/** The internal part of a WritableStream. */
/** It is the queue of its write requests. A member that the prototype has, it has of its own once that changes. */
class Writable extends Queue<WriteRequest> {
  declare state: WritableState;
  declare storedError: unknown;
  declare writer: Writer | undefined;
  declare controller: WritableController;
  declare inFlightWriteRequest: Promise<void> | undefined;
  declare closeRequest: Promise<void> | undefined;
  declare inFlightCloseRequest: Promise<void> | undefined;
  declare pendingAbortRequest: AbortRequest | undefined;
  declare hasBackpressure: boolean;
  /** What `closedPromiseOf` gave out. */
  declare closedPromise: Promise<void> | undefined;
  /** Only the writable side of a stream with a native codec has it. */
  declare codec: Codec | undefined;
  static {
    defineMember(this.prototype, "state", "writable");
    defineMember(this.prototype, "storedError", undefined);
    defineMember(this.prototype, "writer", undefined);
    defineMember(this.prototype, "controller", undefined);
    defineMember(this.prototype, "inFlightWriteRequest", undefined);
    defineMember(this.prototype, "closeRequest", undefined);
    defineMember(this.prototype, "inFlightCloseRequest", undefined);
    defineMember(this.prototype, "pendingAbortRequest", undefined);
    defineMember(this.prototype, "hasBackpressure", false);
    defineMember(this.prototype, "closedPromise", undefined);
    defineMember(this.prototype, "codec", undefined);
  }
  #facade: object | undefined;

  constructor(facade?: object) {
    super();
    this.#facade = facade;
    if (facade !== undefined) writableBrand.attach(facade, this);
  }

  get facade(): object {
    let facade = this.#facade;
    if (facade === undefined) {
      facade = this.#facade = create(writableStreamPrototype) as object;
      writableBrand.attach(facade, this);
    }
    return facade;
  }
}

const writableBrand: Brand<Writable> = createBrand();
const writerBrand: Brand<Writer> = createBrand();
const controllerBrand: Brand<WritableController> = createBrand();

const nowhereToWrite: SinkAlgorithms = {
  write: () => undefined,
  close: () => undefined,
  abort: () => resolvedWith(undefined),
};

/** The underlying sink that a program gave to the constructor. */
class ScriptSink implements SinkAlgorithms {
  readonly #sink: unknown;
  readonly #write: Function | undefined;
  readonly #close: Function | undefined;
  readonly #abort: Function | undefined;

  constructor({ object, write, close, abort }: UnderlyingSink) {
    this.#sink = object;
    this.#write = write;
    this.#close = close;
    this.#abort = abort;
  }

  write(chunk: unknown, controller: WritableController): Promise<unknown> | undefined {
    if (this.#write === undefined) return undefined;
    try {
      return pendingResult(this.#write.$call(this.#sink, chunk, controller.facade));
    } catch (error) {
      return rejectedWith(error);
    }
  }

  close(): Promise<unknown> | undefined {
    if (this.#close === undefined) return undefined;
    try {
      return pendingResult(this.#close.$call(this.#sink));
    } catch (error) {
      return rejectedWith(error);
    }
  }

  abort(reason: unknown): Promise<unknown> {
    if (this.#abort === undefined) return resolvedWith(undefined);
    try {
      return resolvedWith(this.#abort.$call(this.#sink, reason));
    } catch (error) {
      return rejectedWith(error);
    }
  }
}

/** WritableStreamCloseQueuedOrInFlight */
const isClosing = (stream: Writable): boolean =>
  stream.closeRequest !== undefined || stream.inFlightCloseRequest !== undefined;

/** WritableStreamAbort */
function abortStream(stream: Writable, reason: unknown): Promise<void> {
  if (stream.state === "closed" || stream.state === "errored") return resolvedWith(undefined);
  stream.controller.signalAbort(reason);
  const state = stream.state as WritableState;
  if (state === "closed" || state === "errored") return resolvedWith(undefined);
  if (stream.pendingAbortRequest !== undefined) return stream.pendingAbortRequest.promise;
  const wasAlreadyErroring = state === "erroring";
  const promise = $newPromise<void>();
  stream.pendingAbortRequest = { promise, reason: wasAlreadyErroring ? undefined : reason, wasAlreadyErroring };
  if (!wasAlreadyErroring) startErroring(stream, reason);
  return promise;
}

/** WritableStreamClose */
function closeStream(stream: Writable): Promise<void> {
  const { state, writer } = stream;
  if (state === "closed" || state === "errored") {
    return rejectedWith($ERR_INVALID_STATE_TypeError("Cannot close a WritableStream that is closed or errored"));
  }
  const promise = $newPromise<void>();
  stream.closeRequest = promise;
  if (writer !== undefined && stream.hasBackpressure && state === "writable") $resolvePromise(writer.ready, undefined);
  stream.controller.close();
  return promise;
}

/** WritableStreamDealWithRejection */
function dealWithRejection(stream: Writable, reason: unknown): void {
  if (stream.state === "writable") startErroring(stream, reason);
  else finishErroring(stream);
}

/** WritableStreamStartErroring */
function startErroring(stream: Writable, reason: unknown): void {
  stream.state = "erroring";
  stream.storedError = reason;
  stream.writer?.rejectReady(reason);
  if (stream.inFlightWriteRequest !== undefined) stream.codec?.abandon();
  const isBusy = stream.inFlightWriteRequest !== undefined || stream.inFlightCloseRequest !== undefined;
  if (!isBusy && stream.controller.isStarted) finishErroring(stream);
}

/** WritableStreamFinishErroring */
function finishErroring(stream: Writable): void {
  const { storedError, controller } = stream;
  stream.state = "errored";
  if (stream.closedPromise !== undefined) rejectAsHandled(stream.closedPromise, storedError);
  resetQueue(controller);
  while (stream.length > 0) $rejectPromise(stream.shift().promise, storedError);
  const { pendingAbortRequest } = stream;
  if (pendingAbortRequest === undefined) {
    rejectCloseAndClosed(stream);
    return;
  }
  const { promise, reason, wasAlreadyErroring } = pendingAbortRequest;
  stream.pendingAbortRequest = undefined;
  if (wasAlreadyErroring) {
    $rejectPromise(promise, storedError);
    rejectCloseAndClosed(stream);
    return;
  }
  react(
    controller.abortSteps(reason),
    () => {
      $resolvePromise(promise, undefined);
      rejectCloseAndClosed(stream);
    },
    error => {
      $rejectPromise(promise, error);
      rejectCloseAndClosed(stream);
    },
  );
}

/** WritableStreamRejectCloseAndClosedPromiseIfNeeded */
function rejectCloseAndClosed(stream: Writable): void {
  const { closeRequest, writer, storedError } = stream;
  if (closeRequest !== undefined) {
    stream.closeRequest = undefined;
    $rejectPromise(closeRequest, storedError);
  }
  if (writer !== undefined) rejectAsHandled(writer.closedPromise, storedError);
}

/** WritableStreamFinishInFlightClose */
function finishClose(stream: Writable): void {
  $resolvePromise(stream.inFlightCloseRequest!, undefined);
  stream.inFlightCloseRequest = undefined;
  if (stream.state === "erroring") {
    stream.storedError = undefined;
    if (stream.pendingAbortRequest !== undefined) {
      $resolvePromise(stream.pendingAbortRequest.promise, undefined);
      stream.pendingAbortRequest = undefined;
    }
  }
  stream.state = "closed";
  if (stream.closedPromise !== undefined) $resolvePromise(stream.closedPromise, undefined);
  if (stream.writer !== undefined) $resolvePromise(stream.writer.closedPromise, undefined);
}

/** WritableStreamFinishInFlightCloseWithError */
function finishCloseWithError(stream: Writable, reason: unknown): void {
  $rejectPromise(stream.inFlightCloseRequest!, reason);
  stream.inFlightCloseRequest = undefined;
  if (stream.pendingAbortRequest !== undefined) {
    $rejectPromise(stream.pendingAbortRequest.promise, reason);
    stream.pendingAbortRequest = undefined;
  }
  dealWithRejection(stream, reason);
}

/** WritableStreamUpdateBackpressure */
function updateBackpressure(stream: Writable, hasBackpressure: boolean): void {
  if (stream.hasBackpressure !== hasBackpressure) stream.writer?.didChangeBackpressure(hasBackpressure);
  stream.hasBackpressure = hasBackpressure;
}

/** What `controller.error(reason)` does. */
function errorStream(stream: Writable, reason: unknown): void {
  stream.controller.errorIfNeeded(reason);
}

/** The promise behind `$webStreamClosedPromise`: it settles with the stream and locks nothing. */
function closedPromiseOf(stream: Writable): Promise<void> {
  return (stream.closedPromise ??=
    stream.state === "closed"
      ? resolvedWith(undefined)
      : stream.state === "errored"
        ? rejectedWithAsHandled(stream.storedError)
        : $newPromise<void>());
}

/** The internal part of a WritableStreamDefaultWriter. */
class Writer {
  stream: Writable | undefined;
  closedPromise: Promise<void>;
  /** Nothing: `backpressure` of the stream tells what it is, and nobody has asked. */
  #ready: Promise<void> | undefined;

  /** SetUpWritableStreamDefaultWriter */
  constructor(stream: Writable) {
    if (stream.writer !== undefined) throw $ERR_INVALID_STATE_TypeError("WritableStream is locked");
    const { state, storedError } = stream;
    if (state === "writable") {
      this.#ready = isClosing(stream) ? resolvedWith(undefined) : undefined;
      this.closedPromise = $newPromise<void>();
    } else if (state === "erroring") {
      this.#ready = rejectedWithAsHandled(storedError);
      this.closedPromise = $newPromise<void>();
    } else if (state === "closed") {
      this.#ready = resolvedWith(undefined);
      this.closedPromise = resolvedWith(undefined);
    } else {
      this.#ready = rejectedWithAsHandled(storedError);
      this.closedPromise = rejectedWithAsHandled(storedError);
    }
    this.stream = stream;
    stream.writer = this;
  }

  /** [[readyPromise]] */
  get ready(): Promise<void> {
    return (this.#ready ??= this.stream?.hasBackpressure ? $newPromise<void>() : resolvedWith(undefined));
  }

  didChangeBackpressure(hasBackpressure: boolean): void {
    if (hasBackpressure) this.#ready = undefined;
    else if (this.#ready !== undefined) $resolvePromise(this.#ready, undefined);
  }

  /** WritableStreamDefaultWriterEnsureReadyPromiseRejected */
  rejectReady(reason: unknown): void {
    if (this.#ready !== undefined && isPending(this.#ready)) rejectAsHandled(this.#ready, reason);
    else this.#ready = rejectedWithAsHandled(reason);
  }

  /** WritableStreamDefaultWriterEnsureClosedPromiseRejected */
  rejectClosed(reason: unknown): void {
    if (isPending(this.closedPromise)) rejectAsHandled(this.closedPromise, reason);
    else this.closedPromise = rejectedWithAsHandled(reason);
  }

  /** WritableStreamDefaultWriterGetDesiredSize */
  get desiredSize(): number | null {
    const { state, controller } = this.stream!;
    if (state === "errored" || state === "erroring") return null;
    return state === "closed" ? 0 : controller.desiredSize;
  }

  /** WritableStreamDefaultWriterCloseWithErrorPropagation */
  closeWithErrorPropagation(): Promise<void> {
    const stream = this.stream!;
    if (isClosing(stream) || stream.state === "closed") return resolvedWith(undefined);
    return stream.state === "errored" ? rejectedWith(stream.storedError) : closeStream(stream);
  }

  /** WritableStreamDefaultWriterRelease */
  release(): void {
    const error = $ERR_INVALID_STATE_TypeError("Writer has been released");
    this.rejectReady(error);
    this.rejectClosed(error);
    this.stream!.writer = undefined;
    this.stream = undefined;
  }

  /** WritableStreamDefaultWriterWrite */
  write(chunk: unknown): Promise<void> {
    const stream = this.stream!;
    const { controller } = stream;
    const size = controller.sizeOf(chunk);
    if (this.stream !== stream) {
      return rejectedWith(
        $makeTypeError("This WritableStreamDefaultWriter was released while the queuing strategy's size() was running"),
      );
    }
    const { state } = stream;
    if (state === "errored") return rejectedWith(stream.storedError);
    if (isClosing(stream) || state === "closed") {
      return rejectedWith($makeTypeError("Cannot write to a WritableStream that is closing or closed"));
    }
    if (state === "erroring") return rejectedWith(stream.storedError);
    const request = new WriteRequest();
    stream.push(request);
    controller.write(chunk, size);
    return request.promise;
  }
}

/** The chunk that stands for the end of the stream in the queue of a controller. */
const closeSentinel = {};

/** The internal part of a WritableStreamDefaultController. */
class WritableController extends Queue<any> implements QueueWithSizes {
  readonly stream: Writable;
  algorithms: SinkAlgorithms;
  declare sizeAlgorithm: Strategy["size"];
  readonly highWaterMark: number;
  declare queueTotalSize: number;
  declare isStarted: boolean;
  static {
    defineMember(this.prototype, "sizeAlgorithm", undefined);
    defineMember(this.prototype, "queueTotalSize", 0);
    defineMember(this.prototype, "isStarted", false);
  }
  /** Made when `signal` is read. */
  #abortController: AbortController | undefined = undefined;
  #abortRequest: { readonly reason: unknown } | undefined = undefined;
  #facade: object | undefined;

  constructor(stream: Writable, algorithms: SinkAlgorithms, highWaterMark: number, size: Strategy["size"]) {
    super();
    this.stream = stream;
    this.algorithms = algorithms;
    this.highWaterMark = highWaterMark;
    if (size !== undefined) this.sizeAlgorithm = size;
    stream.controller = this;
    updateBackpressure(stream, this.hasBackpressure);
  }

  get facade(): object {
    let facade = this.#facade;
    if (facade === undefined) {
      facade = this.#facade = create(controllerPrototype) as object;
      controllerBrand.attach(facade, this);
    }
    return facade;
  }

  get signal(): AbortSignal {
    let controller = this.#abortController;
    if (controller === undefined) {
      controller = this.#abortController = native.createAbortController();
      if (this.#abortRequest !== undefined) native.abort(controller, this.#abortRequest.reason);
    }
    return native.signalOf(controller);
  }

  signalAbort(reason: unknown): void {
    if (this.#abortController !== undefined) native.abort(this.#abortController, reason);
    else this.#abortRequest ??= { reason };
  }

  /** WritableStreamDefaultControllerGetDesiredSize */
  get desiredSize(): number {
    return this.highWaterMark - this.queueTotalSize;
  }

  /** WritableStreamDefaultControllerGetBackpressure */
  get hasBackpressure(): boolean {
    return this.desiredSize <= 0;
  }

  /** WritableStreamDefaultControllerGetChunkSize */
  sizeOf(chunk: unknown): number {
    const { sizeAlgorithm } = this;
    if (sizeAlgorithm === undefined) return 1;
    try {
      return +(sizeAlgorithm(chunk) as number);
    } catch (error) {
      this.errorIfNeeded(error);
      return 1;
    }
  }

  /** WritableStreamDefaultControllerWrite */
  write(chunk: unknown, size: number): void {
    const { stream } = this;
    try {
      enqueueValueWithSize(this, chunk, size);
    } catch (error) {
      this.errorIfNeeded(error);
      return;
    }
    if (!isClosing(stream) && stream.state === "writable") updateBackpressure(stream, this.hasBackpressure);
    advanceQueue(this);
  }

  /** WritableStreamDefaultControllerClose */
  close(): void {
    enqueueValueWithSize(this, closeSentinel, 0);
    advanceQueue(this);
  }

  /** WritableStreamDefaultControllerError */
  error(reason: unknown): void {
    startErroring(this.stream, reason);
    this.clearAlgorithms();
  }

  /** WritableStreamDefaultControllerErrorIfNeeded */
  errorIfNeeded(reason: unknown): void {
    if (this.stream.state === "writable") this.error(reason);
  }

  /** [[AbortSteps]] */
  abortSteps(reason: unknown): Promise<unknown> {
    const aborted = this.algorithms.abort(reason);
    this.clearAlgorithms();
    return aborted;
  }

  /** WritableStreamDefaultControllerClearAlgorithms */
  clearAlgorithms(): void {
    this.algorithms = nowhereToWrite;
    this.sizeAlgorithm = undefined;
  }
}

/** WritableStreamDefaultControllerAdvanceQueueIfNeeded */
function advanceQueue(controller: WritableController): void {
  const { stream } = controller;
  if (!controller.isStarted || stream.inFlightWriteRequest !== undefined) return;
  if (stream.state === "erroring") {
    finishErroring(stream);
    return;
  }
  const { first } = controller;
  if (first === undefined) return;
  if (first.value === closeSentinel) processClose(controller);
  else processWrite(controller, first.value);
}

/** WritableStreamDefaultControllerProcessClose */
function processClose(controller: WritableController): void {
  const { stream } = controller;
  stream.inFlightCloseRequest = stream.closeRequest;
  stream.closeRequest = undefined;
  dequeueValue(controller);
  const closed = controller.algorithms.close();
  controller.clearAlgorithms();
  reactToAlgorithm(closed, finishClose, finishCloseWithError, stream);
}

/** WritableStreamDefaultControllerProcessWrite */
function processWrite(controller: WritableController, chunk: unknown): void {
  const { stream } = controller;
  stream.inFlightWriteRequest = stream.shift().promise;
  reactToAlgorithm(controller.algorithms.write(chunk, controller), didWrite, failedToWrite, controller);
}

function didWrite(controller: WritableController): void {
  const { stream } = controller;
  $resolvePromise(stream.inFlightWriteRequest!, undefined);
  stream.inFlightWriteRequest = undefined;
  dequeueValue(controller);
  if (!isClosing(stream) && stream.state === "writable") updateBackpressure(stream, controller.hasBackpressure);
  advanceQueue(controller);
}

function failedToWrite(controller: WritableController, reason: unknown): void {
  const { stream } = controller;
  if (stream.state === "writable") controller.clearAlgorithms();
  $rejectPromise(stream.inFlightWriteRequest!, reason);
  stream.inFlightWriteRequest = undefined;
  dealWithRejection(stream, reason);
}

function controllerStarted(controller: WritableController): void {
  controller.isStarted = true;
  advanceQueue(controller);
}

function failedToStart(controller: WritableController, reason: unknown): void {
  controller.isStarted = true;
  dealWithRejection(controller.stream, reason);
}

/** CreateWritableStream */
function createStream(
  algorithms: SinkAlgorithms,
  startResult: unknown,
  highWaterMark: number,
  size: Strategy["size"],
): Writable {
  const stream = new Writable();
  const controller = new WritableController(stream, algorithms, highWaterMark, size);
  reactToStart(startResult, controllerStarted, failedToStart, controller);
  return stream;
}

interface UnderlyingSink {
  readonly object: any;
  readonly abort: Function | undefined;
  readonly close: Function | undefined;
  readonly start: Function | undefined;
  readonly write: Function | undefined;
}

/** Converts an UnderlyingSink, in the order of the alphabet. */
function toUnderlyingSink(sink: any): UnderlyingSink {
  const owner = "underlying sink";
  const abort = callbackMember(sink, "abort", owner);
  const close = callbackMember(sink, "close", owner);
  const start = callbackMember(sink, "start", owner);
  const { type } = sink;
  const write = callbackMember(sink, "write", owner);
  if (type !== undefined) {
    $throwRangeError("The underlying sink's 'type' property is reserved and must not be present");
  }
  return { object: sink, abort, close, start, write };
}

const WritableStream = constructorOf(function WritableStream(
  this: Function | undefined,
  underlyingSink: any = undefined,
  strategy: any = undefined,
) {
  if (this === undefined) throwCalledWithoutNew("WritableStream");
  if (underlyingSink !== undefined && !$isObject(underlyingSink)) {
    $throwTypeError("WritableStream constructor takes an object as first argument");
  }
  const converted = toStrategy(strategy, "The queuing strategy must be an object");
  const object = createFrom(this, writableStreamPrototype);
  const sink = underlyingSink === undefined ? undefined : toUnderlyingSink(underlyingSink);
  const highWaterMark = highWaterMarkOf(converted, 1);
  const algorithms = sink === undefined ? nowhereToWrite : new ScriptSink(sink);
  const controller = new WritableController(new Writable(object), algorithms, highWaterMark, converted.size);
  const started = callStart(sink, controller);
  reactToStart(started, controllerStarted, failedToStart, controller);
  return object;
});

function toWritable(value: unknown): Writable {
  const stream = writableBrand.of(value);
  if (stream === undefined) throw $ERR_INVALID_THIS("WritableStream");
  return stream;
}

const alreadyClosing = () => $ERR_INVALID_STATE_TypeError("Cannot close a WritableStream that is already closing");

const writableStreamPrototype = {
  constructor: WritableStream,
  get locked(): boolean {
    return toWritable(this).writer !== undefined;
  },
  abort(reason: unknown = undefined): Promise<void> {
    const stream = writableBrand.of(this);
    if (stream === undefined) {
      return rejectedWith($makeTypeError("WritableStream.prototype.abort can only be called on a WritableStream"));
    }
    if (stream.writer !== undefined) {
      return rejectedWith($ERR_INVALID_STATE_TypeError("Cannot abort a locked WritableStream"));
    }
    return abortStream(stream, reason);
  },
  close(): Promise<void> {
    const stream = writableBrand.of(this);
    if (stream === undefined) {
      return rejectedWith($makeTypeError("WritableStream.prototype.close can only be called on a WritableStream"));
    }
    if (stream.writer !== undefined) {
      return rejectedWith($ERR_INVALID_STATE_TypeError("Cannot close a locked WritableStream"));
    }
    return isClosing(stream) ? rejectedWith(alreadyClosing()) : closeStream(stream);
  },
  getWriter(): object {
    const writer = new Writer(toWritable(this));
    const facade = create(writerPrototype) as object;
    writerBrand.attach(facade, writer);
    return facade;
  },
};

defineInterface(WritableStream, writableStreamPrototype, value => {
  const stream = writableBrand.of(value);
  return stream && { locked: stream.writer !== undefined, state: stream.state };
});

const WritableStreamDefaultWriter = constructorOf(function WritableStreamDefaultWriter(
  this: Function | undefined,
  stream: unknown,
) {
  if (this === undefined) throwCalledWithoutNew("WritableStreamDefaultWriter");
  const writable = writableBrand.of(stream);
  if (writable === undefined) {
    $throwTypeError("WritableStreamDefaultWriter constructor requires a WritableStream as its first argument");
  }
  const object = createFrom(this, writerPrototype);
  writerBrand.attach(object, new Writer(writable));
  return object;
});

const wrongGetter = (name: string) =>
  $makeTypeError(`The '${name}' getter can only be used on a WritableStreamDefaultWriter`);
const wrongMethod = (name: string) =>
  $makeTypeError(`WritableStreamDefaultWriter.prototype.${name} can only be called on a WritableStreamDefaultWriter`);
const notBound = () => $ERR_INVALID_STATE_TypeError("Writer is not bound to a WritableStream");

const writerPrototype = {
  constructor: WritableStreamDefaultWriter,
  get closed(): Promise<void> {
    const writer = writerBrand.of(this);
    return writer === undefined ? rejectedWith(wrongGetter("closed")) : writer.closedPromise;
  },
  get desiredSize(): number | null {
    const writer = writerBrand.of(this);
    if (writer === undefined) throw $ERR_INVALID_THIS("WritableStreamDefaultWriter");
    if (writer.stream === undefined) throw notBound();
    return writer.desiredSize;
  },
  get ready(): Promise<void> {
    const writer = writerBrand.of(this);
    return writer === undefined ? rejectedWith(wrongGetter("ready")) : writer.ready;
  },
  abort(reason: unknown = undefined): Promise<void> {
    const writer = writerBrand.of(this);
    if (writer === undefined) return rejectedWith(wrongMethod("abort"));
    return writer.stream === undefined ? rejectedWith(notBound()) : abortStream(writer.stream, reason);
  },
  close(): Promise<void> {
    const writer = writerBrand.of(this);
    if (writer === undefined) return rejectedWith(wrongMethod("close"));
    if (writer.stream === undefined) return rejectedWith(notBound());
    return isClosing(writer.stream) ? rejectedWith(alreadyClosing()) : closeStream(writer.stream);
  },
  releaseLock(): void {
    const writer = writerBrand.of(this);
    if (writer === undefined) throw $ERR_INVALID_THIS("WritableStreamDefaultWriter");
    if (writer.stream !== undefined) writer.release();
  },
  write(chunk: unknown = undefined): Promise<void> {
    const writer = writerBrand.of(this);
    if (writer === undefined) return rejectedWith(wrongMethod("write"));
    return writer.stream === undefined ? rejectedWith(notBound()) : writer.write(chunk);
  },
};

defineInterface(WritableStreamDefaultWriter, writerPrototype, value => {
  const writer = writerBrand.of(value);
  return (
    writer && {
      stream: writer.stream?.facade,
      close: writer.closedPromise,
      ready: writer.ready,
      desiredSize: writer.stream === undefined ? null : writer.desiredSize,
    }
  );
});

function WritableStreamDefaultController() {
  throwIllegalConstructor();
}

function toController(value: unknown): WritableController {
  const controller = controllerBrand.of(value);
  if (controller === undefined) throw $ERR_INVALID_THIS("WritableStreamDefaultController");
  return controller;
}

const controllerPrototype = {
  constructor: WritableStreamDefaultController,
  get signal(): AbortSignal {
    return toController(this).signal;
  },
  error(reason: unknown = undefined): void {
    toController(this).errorIfNeeded(reason);
  },
};

defineInterface(WritableStreamDefaultController, controllerPrototype, value => {
  const controller = controllerBrand.of(value);
  return controller && { stream: controller.stream.facade };
});

export default {
  WritableStream,
  WritableStreamDefaultWriter,
  WritableStreamDefaultController,
  Writable,
  Writer,
  WritableController,
  writableBrand,
  isClosing,
  abortStream,
  errorStream,
  closedPromiseOf,
  createStream,
};
