/**
 * Streams whose chunks go to a sink that Rust implements: a response of `Bun.serve`, the body of a `fetch`, a file, an
 * upload. Rust calls `assignToStream` with the ReadableSinkController (Sink.bind.ts) of the sink. A direct stream gets
 * this controller, any other is read by a pump that writes to it.
 */
import type { ReadableController, ReadManyResult, ReadRequest } from "./readable";
import type { Codec } from "./transform";

/** Never seen by a script before it is the controller of a direct stream. */
export type NativeSink = object;

/** The methods of ReadableSinkController and its fields, whatever the program does to its prototype. */
export interface SinkBinding {
  isDetached(sink: NativeSink): boolean;
  start(sink: NativeSink, highWaterMark: number): void;
  /**
   * The chunk is a string, a buffer or a view. A negative number or a pending promise: the sink is full and calls
   * `onReady` later.
   */
  write(sink: NativeSink, chunk: unknown): unknown;
  end(sink: NativeSink): unknown;
  /** `close(error)`. A falsy error closes the sink well. */
  close(sink: NativeSink, error: unknown): void;
  /** It fails for any error. */
  closeWithError(sink: NativeSink, error: unknown): void;
  /** `onClose` and `onReady` of the sink go to `source` from now on. */
  connect(sink: NativeSink, stream: object, source: object): void;
  setClosePromise(sink: NativeSink, promise: Promise<void>): void;
  takeClosePromise(sink: NativeSink): Promise<void> | undefined;
  /** What the source gave to `close(error)`. */
  failReason(sink: NativeSink): unknown;
  /** The owner of the sink does not end the stream when the sink closes. */
  clearPipeStream(sink: NativeSink): void;
}

const native = $cpp("glue/streams_bun.c", "createSinkBinding") as SinkBinding;
const {
  native: streams,
  resolvedWith,
  markAsHandled,
  rejectAsHandled,
  rejectedWithAsHandled,
  defineMember,
} = require("internal/webstreams/shared") as typeof import("./shared").default;
const {
  readableBrand,
  nothingToRead,
  callInContext,
  isLocked,
  closeIfReadable,
  takeAsBody,
  cancelStream,
  failStream,
  startLazySource,
  acquireReader,
} = require("internal/webstreams/readable") as typeof import("./readable").default;
const { DirectSource, pendingDirectSource } =
  require("internal/webstreams/direct") as typeof import("./direct").default;

const { react, defer } = streams;

type Readable = InstanceType<typeof import("./readable").default.Readable>;
type DefaultReader = InstanceType<typeof import("./readable").default.DefaultReader>;
type DirectSource = InstanceType<typeof DirectSource>;

const minHighWaterMark = 64;

/** Stands for a native sink that a direct stream writes to. No reader can get at such a stream. */
class SinkController implements ReadableController {
  readonly stream: Readable;
  algorithms = nothingToRead;
  readonly facade: NativeSink;
  declare readonly isByteController: false;
  declare readonly queueLength: 0;
  declare readonly refusesReads: false;
  static {
    defineMember(this.prototype, "isByteController", false);
    defineMember(this.prototype, "queueLength", 0);
    defineMember(this.prototype, "refusesReads", false);
  }

  constructor(stream: Readable, sink: NativeSink) {
    this.stream = stream;
    this.facade = sink;
    stream.controller = this;
  }

  pullSteps(request: ReadRequest): void {
    request.error($ERR_INVALID_STATE_TypeError("This ReadableStream is locked to a native sink"));
  }

  cancelSteps(reason: unknown): Promise<unknown> {
    native.close(this.facade, reason);
    return resolvedWith(undefined);
  }

  releaseSteps(): void {}

  error(reason: unknown): void {
    if (this.stream.state === "readable") failStream(this.stream, reason);
  }

  drainInto(): number {
    return 0;
  }
}

/** Calls `pull(sink)` once. Returns a promise for the end of the stream, unless that has come already. */
function runDirectSource(stream: Readable, source: DirectSource, sink: NativeSink): Promise<unknown> | undefined {
  stream.lazySource = undefined;
  if (!source.hasPull) {
    native.end(sink);
    return undefined;
  }
  new SinkController(stream, sink);
  const { highWaterMark } = stream;
  native.start(
    sink,
    highWaterMark !== undefined && highWaterMark >= minHighWaterMark ? highWaterMark : minHighWaterMark,
  );
  native.connect(sink, stream.facade, source);
  stream.isLockedWithoutReader = true;
  takeAsBody(stream);
  const pulled = source.pull(sink);
  if ($isPromise(pulled)) {
    react(
      pulled,
      () => directPullEnded(sink),
      reason => directPullFailed(sink, reason),
    );
  }
  const reason = native.failReason(sink);
  if (reason !== undefined) return rejectedWithAsHandled(reason);
  if (stream.state !== "readable") return undefined;
  const closed = $newPromise<void>();
  native.setClosePromise(sink, closed);
  return closed;
}

/** `pull()` does not run again, so this is the end. What `end()` throws goes to the owner of the sink. */
function directPullEnded(sink: NativeSink): void {
  const closed = native.takeClosePromise(sink);
  try {
    native.end(sink);
    if (closed !== undefined) $resolvePromise(closed, undefined);
  } catch (error) {
    if (closed !== undefined) rejectAsHandled(closed, error);
  }
}

function directPullFailed(sink: NativeSink, reason: unknown): void {
  if (native.isDetached(sink)) return;
  const closed = native.takeClosePromise(sink);
  let error = reason;
  try {
    native.close(sink, reason || new Error("pull() rejected"));
  } catch (thrown) {
    error = thrown;
  }
  if (closed !== undefined) rejectAsHandled(closed, error);
}

/**
 * The sink of a direct stream has closed. `isSinkGone`: not by the source, but because the other end went away. Only
 * then the source is cancelled.
 */
function directSinkClosed(
  sink: NativeSink,
  source: DirectSource,
  closed: Promise<void> | undefined,
  stream: Readable | undefined,
  reason: unknown,
  isSinkGone: boolean,
): void {
  if (stream !== undefined) {
    stream.controller = undefined;
    stream.lazySource = undefined;
    stream.reader = undefined;
    stream.isLockedWithoutReader = false;
    stream.state = reason ? "errored" : "closed";
    if (reason) stream.storedError = reason;
    if (stream.closedPromise !== undefined) {
      if (reason) rejectAsHandled(stream.closedPromise, reason);
      else $resolvePromise(stream.closedPromise, undefined);
    }
  }
  if (closed !== undefined) {
    if (reason) rejectAsHandled(closed, reason);
    else $resolvePromise(closed, undefined);
  }
  native.end(sink);
  if (!isSinkGone || stream === undefined) return;
  const cancelled = source.cancelNow(stream, reason);
  if ($isPromise(cancelled)) markAsHandled(cancelled);
}

const takeChunk = (pump: SinkPump, chunk: unknown): void => pump.take(chunk);
const endPump = (pump: SinkPump): void => pump.end();
const failPump = (pump: SinkPump, reason: unknown): void => pump.failUnlessFailed(reason);

/** Reads a stream and writes its chunks to a sink. It is its own read request. */
class SinkPump implements ReadRequest {
  next: ReadRequest | undefined = undefined;
  readonly #sink: NativeSink;
  /** What Rust waits for: the result of `end()` of the sink, or the error. */
  readonly result: Promise<unknown>;
  /** Nothing once the pump is done. */
  #stream: Readable | undefined;
  #reader: DefaultReader | undefined;
  /** Chunks that wait until the sink has room again. */
  #waiting: unknown[] | undefined = undefined;
  #isStarted = false;
  /** The sink is not to be closed any more. */
  #isClosed = false;
  #hasFailed = false;
  #waitsForSink = false;
  /** The codec behind the stream writes to the sink itself. The pump still writes what was in the queue. */
  #codec: Codec | undefined = undefined;
  declare readonly awaited: undefined;
  static {
    defineMember(this.prototype, "awaited", undefined);
  }

  constructor(stream: Readable, reader: DefaultReader, sink: NativeSink, result: Promise<unknown>) {
    this.#stream = stream;
    this.#reader = reader;
    this.#sink = sink;
    this.result = result;
    reader.pipeOperation = this;
  }

  begin(): void {
    const { codec, controller } = this.#stream!;
    if (
      codec !== undefined &&
      !codec.hasSink &&
      controller?.algorithms !== nothingToRead &&
      !native.isDetached(this.#sink)
    ) {
      codec.attachSink(this.#sink, native.write);
      this.#codec = codec;
    }
    this.#guard(() => {
      const batch = this.#reader!.readMany();
      if (!$isPromise(batch)) {
        this.#writeBatch(batch as ReadManyResult);
        return;
      }
      this.#start();
      react(
        batch,
        value => {
          if (!this.#hasFailed) this.#guard(() => this.#writeBatch(value));
        },
        error => this.failUnlessFailed(error),
      );
    });
  }

  /** Before the sink ends, so that the codec finds none. */
  #detachCodec(): void {
    const codec = this.#codec;
    this.#codec = undefined;
    codec?.detachSink();
  }

  /** An error of the stream or of the sink ends the pump. */
  #guard(job: () => void): void {
    try {
      job();
    } catch (error) {
      this.fail(error);
    }
  }

  chunk(chunk: unknown): void {
    defer(takeChunk, this, chunk);
  }

  close(): void {
    defer(endPump, this);
  }

  error(reason: unknown): void {
    defer(failPump, this, reason);
  }

  take(chunk: unknown): void {
    if (this.#hasFailed) return;
    this.#guard(() => {
      if (this.#write([chunk])) this.#goOn();
    });
  }

  end(): void {
    if (!this.#hasFailed) this.#guard(() => this.#finish());
  }

  failUnlessFailed(reason: unknown): void {
    if (!this.#hasFailed) this.fail(reason);
  }

  #start(): void {
    const stream = this.#stream!;
    native.connect(this.#sink, stream.facade, this);
    native.start(this.#sink, stream.highWaterMark || 0);
    this.#isStarted = true;
  }

  #writeBatch({ value, done }: ReadManyResult): void {
    if (done) {
      this.#finish();
      return;
    }
    if (!this.#isStarted) this.#start();
    if (this.#write(value)) this.#goOn();
  }

  /** Returns whether the sink takes more. If it does not, `sinkReady` goes on with the rest. */
  #write(chunks: unknown[]): boolean {
    for (let i = 0; i < chunks.length; i++) {
      const written = native.write(this.#sink, chunks[i]);
      let isFull = typeof written === "number" && written < 0;
      if ($isPromise(written)) {
        markAsHandled(written);
        const status = $peekPromiseStatus(written);
        if (status === 2) throw $peekPromiseSettledValue(written);
        isFull = status === 0;
      }
      if (!isFull) continue;
      const rest: unknown[] = [];
      while (++i < chunks.length) $arrayPush(rest, chunks[i]);
      this.#waiting = rest.length > 0 ? rest : undefined;
      this.#waitsForSink = true;
      return false;
    }
    return true;
  }

  #goOn(): void {
    if (this.#isClosed || this.#stream?.state === "closed") this.#finish();
    else this.#reader!.read(this);
  }

  #goOnWithWaiting(): void {
    const waiting = this.#waiting;
    this.#waiting = undefined;
    if (this.#isClosed) this.#finish();
    else if (waiting === undefined) this.#reader!.read(this);
    else if (this.#write(waiting)) this.#goOn();
  }

  #finish(): void {
    this.#isClosed = true;
    this.#detachCodec();
    const result = native.end(this.#sink);
    this.#letGo();
    $resolvePromise(this.result, result);
  }

  /** Releases the reader, unless the pump failed: then the stream stays locked. */
  #letGo(): void {
    const reader = this.#reader;
    this.#reader = undefined;
    if (reader !== undefined) reader.pipeOperation = undefined;
    if (reader?.stream !== undefined) reader.release();
    this.#detachCodec();
    this.#waiting = undefined;
    this.#waitsForSink = false;
    const stream = this.#stream;
    this.#stream = undefined;
    if (stream === undefined) return;
    stream.controller = undefined;
    if (!this.#hasFailed) closeIfReadable(stream);
  }

  /** The result is settled first, whatever `cancel()` of the stream and `close()` of the sink throw after that. */
  fail(error: unknown): void {
    this.#hasFailed = true;
    const reader = this.#reader;
    this.#reader = undefined;
    if (reader !== undefined) reader.pipeOperation = undefined;
    const wasClosed = this.#isClosed;
    this.#isClosed = true;
    $rejectPromise(this.result, error);
    if (reader !== undefined && this.#stream !== undefined) markAsHandled(cancelStream(this.#stream, error));
    this.#letGo();
    if (!wasClosed) native.closeWithError(this.#sink, error);
  }

  sinkClosed(stream: Readable | undefined, reason: unknown): void {
    this.#guard(() => {
      const wasClosed = this.#hasFailed || this.#isClosed;
      this.#isClosed = true;
      this.#detachCodec();
      native.end(this.#sink);
      if (!wasClosed && stream !== undefined && stream.state !== "closed") {
        markAsHandled(cancelStream(stream, reason));
      }
      this.#goOnIfWaiting();
    });
  }

  sinkReady(): void {
    this.#guard(() => {
      this.#codec?.sinkReady();
      this.#goOnIfWaiting();
    });
  }

  #goOnIfWaiting(): void {
    if (!this.#waitsForSink) return;
    this.#waitsForSink = false;
    this.#goOnWithWaiting();
  }
}

function pumpInto(stream: Readable, sink: NativeSink): Promise<unknown> {
  const result = $newPromise();
  let reader: DefaultReader;
  try {
    startLazySource(stream);
    reader = acquireReader(stream);
  } catch (error) {
    $rejectPromise(result, error);
    if (isLocked(stream)) native.clearPipeStream(sink);
    else markAsHandled(cancelStream(stream, error));
    native.closeWithError(sink, error);
    return result;
  }
  takeAsBody(stream);
  new SinkPump(stream, reader, sink, result).begin();
  return result;
}

function assignToStream(sink: NativeSink, value: unknown): Promise<unknown> | undefined {
  const stream = readableBrand.of(value);
  if (stream === undefined) $throwTypeError("Expected a ReadableStream");
  const source = pendingDirectSource(stream);
  return source === undefined ? pumpInto(stream, sink) : runDirectSource(stream, source, sink);
}

interface SinkClosed {
  readonly pump: SinkPump;
  readonly stream: Readable | undefined;
  readonly reason: unknown;
}

function pumpSinkClosed(this: undefined, { pump, stream, reason }: SinkClosed): void {
  pump.sinkClosed(stream, reason);
}

function pumpSinkReady(this: undefined, pump: SinkPump): void {
  pump.sinkReady();
}

function sinkClosed(
  sink: NativeSink,
  source: unknown,
  closed: Promise<void> | undefined,
  value: unknown,
  reason: unknown,
  isSinkGone: boolean,
): void {
  const stream = readableBrand.of(value);
  if (source instanceof DirectSource) {
    directSinkClosed(sink, source, closed, stream, reason, isSinkGone);
  } else if (source instanceof SinkPump) {
    if (stream === undefined) source.sinkClosed(undefined, reason);
    else callInContext(stream, pumpSinkClosed, undefined, { pump: source, stream, reason });
  }
}

function sinkReady(source: unknown, value: unknown): void {
  if (!(source instanceof SinkPump)) return;
  const stream = readableBrand.of(value);
  if (stream === undefined) source.sinkReady();
  else callInContext(stream, pumpSinkReady, undefined, source);
}

export default { assignToStream, sinkClosed, sinkReady };
