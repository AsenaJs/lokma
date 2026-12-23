/**
 * Bun's `type: "direct"`: the source writes strings and bytes into a sink instead of putting chunks into a queue. The
 * controller here serves readers and the consumers of a whole stream. A native sink that takes such a stream gives the
 * source its own controller (`sink.ts`).
 */
import type { LazySource, ReadableController, ReadRequest } from "./readable";

/** What glue/streams_bun.c does with chunks. */
export interface ChunkBinding {
  /** One ArrayBuffer out of strings, buffers and views. A string counts as UTF-8. */
  concatenate(chunks: unknown[]): ArrayBuffer;
  /**
   * The text of all chunks without a byte order mark at the start. `keepsEmpty`: every buffer had bytes when it was
   * written, so one without them was detached and keeps the strings around it apart.
   */
  textOf(chunks: unknown[], keepsEmpty?: boolean): string;
  /** How long `string` is in UTF-8. */
  utf8LengthOf(string: string): number;
  /** Writes `chunk`, a string, a buffer or a view, into `buffer`. There has to be room for it. */
  writeInto(buffer: ArrayBuffer, offset: number, chunk: unknown): void;
  /** Of a buffer or a view, 0 for a detached one. -1 for any other value. */
  byteLengthOf(value: unknown): number;
  /** Throws if no string can be that long. */
  checkTextLength(length: number): void;
  isAsyncGeneratorFunction(value: object): boolean;
  /** `process.nextTick`, whatever the program has made of it. */
  nextTick(callback: (value: any) => void, value: unknown): void;
  /** Fulfills a pending promise with `value` itself. A `then` of it is not looked at. */
  fulfill(promise: Promise<any>, value: unknown): void;
}

const native = $cpp("glue/streams_bun.c", "createChunkBinding") as ChunkBinding;
const {
  resolvedWith,
  rejectedWith,
  rejectAsHandled,
  native: streams,
  defineMember,
} = require("internal/webstreams/shared") as typeof import("./shared").default;
const {
  Readable,
  PromiseRequest,
  nothingToRead,
  callInContext,
  closeIfReadable,
  failStream,
  forgetSource,
  readRequestCount,
  fulfillRequest,
} = require("internal/webstreams/readable") as typeof import("./readable").default;

const { react } = streams;
const { transferToFixedLength } = ArrayBuffer.prototype;
const { create } = Object;
const { min, max, floor } = Math;

type Readable = InstanceType<typeof Readable>;

/** The underlying source, converted once. It starts with the first use of the stream. */
class DirectSource implements LazySource {
  readonly #object: unknown;
  readonly #pull: Function | undefined;
  readonly #cancel: Function | undefined;
  /** Bun's `close(reason)`: the stream has ended or failed. */
  readonly #close: Function | undefined;

  constructor(object: unknown, pull?: Function, cancel?: Function, close?: Function) {
    this.#object = object;
    this.#pull = pull;
    this.#cancel = cancel;
    this.#close = close;
  }

  get hasPull(): boolean {
    return this.#pull !== undefined;
  }

  start(stream: Readable): void {
    new DirectController(stream, stream.state === "readable" ? this : undefined, new ByteSink(stream.highWaterMark));
  }

  pull(controller: object): unknown {
    if (this.#pull === undefined) {
      $throwTypeError("The 'pull' method of a direct ReadableStream's underlying source is not a function");
    }
    return this.#pull.$call(this.#object, controller);
  }

  /** In the async context in which the stream was made. */
  pullFor(stream: Readable, controller: object): unknown {
    if (this.#pull === undefined) $throwTypeError("underlyingSource.pull is not a function");
    return callInContext(stream, this.#pull, this.#object, controller);
  }

  cancel(stream: Readable, reason: unknown): Promise<unknown> {
    try {
      return resolvedWith(this.cancelNow(stream, reason));
    } catch (error) {
      return rejectedWith(error);
    }
  }

  cancelNow(stream: Readable, reason: unknown): unknown {
    return this.#cancel === undefined ? undefined : callInContext(stream, this.#cancel, this.#object, reason);
  }

  close(reason: unknown): void {
    if (this.#close !== undefined) this.#close.$call(this.#object, reason);
  }
}

/** Where `write()` puts the chunks. */
interface DirectSink {
  /** Returns what `write()` returns. */
  write(chunk: unknown): unknown;
  /** What a reader gets now, if it is anything. */
  take(): Uint8Array | undefined;
  /** The stream has ended. Returns a last chunk for a reader. */
  end(): Uint8Array | undefined;
  /** The stream has failed. */
  fail(error: unknown): void;
}

const defaultHighWaterMark = 64 * 1024;
const maxHighWaterMark = 4294967295;
const maxBufferSize = 2 ** 31 - 1;

/** For readers: all that was written since the last read is one chunk. */
class ByteSink implements DirectSink {
  readonly #highWaterMark: number;
  #buffer: ArrayBuffer | undefined = undefined;
  #capacity = 0;
  #length = 0;
  /** What `write()` returned when the buffer was full. */
  pendingWrite: Promise<number | false> | undefined = undefined;
  #pendingLength = 0;

  constructor(highWaterMark: number | undefined) {
    this.#highWaterMark =
      highWaterMark !== undefined && highWaterMark > 0
        ? min(max(floor(highWaterMark), 1), maxHighWaterMark)
        : defaultHighWaterMark;
  }

  get isEmpty(): boolean {
    return this.#length === 0;
  }

  write(chunk: unknown): number | Promise<number | false> {
    const byteLength = typeof chunk === "string" ? native.utf8LengthOf(chunk) : native.byteLengthOf(chunk);
    if (byteLength < 0) {
      const error = chunk == null ? $ERR_STREAM_NULL_VALUES() : $ERR_INVALID_ARG_TYPE("chunk", "BufferSource", chunk);
      error.message = "write() expects a string, ArrayBufferView, or ArrayBuffer";
      throw error;
    }
    if (byteLength > 0) {
      this.#reserve(this.#length + byteLength);
      native.writeInto(this.#buffer!, this.#length, chunk);
      this.#length += byteLength;
    }
    if (this.#length < this.#highWaterMark) return byteLength;
    if (this.pendingWrite === undefined) {
      this.pendingWrite = $newPromise();
      this.#pendingLength = 0;
    }
    this.#pendingLength = min(this.#pendingLength + byteLength, maxHighWaterMark);
    return this.pendingWrite;
  }

  /** A source that writes steadily fills about what it has filled before. */
  #reserve(length: number): void {
    const buffer = this.#buffer;
    if (buffer === undefined) {
      const capacity = max(length, 64, min(this.#capacity, this.#highWaterMark));
      this.#buffer = $createUninitializedArrayBuffer(capacity);
      this.#capacity = capacity;
    } else if (length > this.#capacity) {
      const capacity = max(length, min(this.#capacity * 2, maxBufferSize));
      this.#buffer = transferToFixedLength.$call(buffer, capacity);
      this.#capacity = capacity;
    }
  }

  take(): Uint8Array | undefined {
    const length = this.#length;
    if (length === 0) return undefined;
    const chunk = new Uint8Array(transferToFixedLength.$call(this.#buffer!, length));
    this.#buffer = undefined;
    this.#length = 0;
    this.settlePendingWrite(this.#pendingLength);
    return chunk;
  }

  end(): Uint8Array | undefined {
    return this.take();
  }

  fail(): void {
    this.#buffer = undefined;
    this.#length = 0;
  }

  /** `false`: nobody will take the bytes. */
  settlePendingWrite(result: number | false): void {
    const { pendingWrite } = this;
    this.pendingWrite = undefined;
    if (pendingWrite !== undefined) $resolvePromise(pendingWrite, result);
  }
}

/** A sink that keeps everything for one consumer, who waits for `result`. */
abstract class CollectingSink implements DirectSink {
  readonly result = $newPromise<any>();
  protected chunks: unknown[] | undefined = [];

  abstract write(chunk: unknown): unknown;
  protected abstract resultOf(chunks: unknown[]): unknown;

  take(): undefined {
    return undefined;
  }

  end(): undefined {
    const { chunks } = this;
    this.chunks = undefined;
    if (chunks !== undefined) $resolvePromise(this.result, this.resultOf(chunks));
  }

  fail(error: unknown): void {
    if (this.chunks === undefined) return;
    this.chunks = undefined;
    rejectAsHandled(this.result, error);
  }
}

class TextSink extends CollectingSink {
  /** Code units of strings and bytes of buffers, counted when they are written. */
  #length = 0;
  /** The code units of the strings since the last buffer that had bytes. `write()` throws if they are too many. */
  #textLength = 0;

  write(chunk: unknown): number {
    const isText = typeof chunk === "string";
    const length = isText ? chunk.length : native.byteLengthOf(chunk);
    if (length < 0) $throwTypeError("Expected text, ArrayBuffer or ArrayBufferView");
    if (length > 0) {
      if (isText) native.checkTextLength(this.#textLength + length);
      $arrayPush(this.chunks!, chunk);
      this.#textLength = isText ? this.#textLength + length : 0;
      this.#length += length;
    }
    return length;
  }

  protected resultOf(chunks: unknown[]): string {
    native.checkTextLength(this.#length);
    return native.textOf(chunks, true);
  }
}

class ArraySink extends CollectingSink {
  write(chunk: any): unknown {
    $arrayPush(this.chunks!, chunk);
    return chunk.byteLength || chunk.length;
  }

  protected resultOf(chunks: unknown[]): unknown[] {
    return chunks;
  }
}

const enum Deferral {
  /** `close()` and `flush()` act at once. */
  Idle = 0,
  /** `pull()` runs: they wait until it returns. */
  Pulling = 1,
  /** One was called meanwhile. */
  Called = 2,
}

class DirectController implements ReadableController {
  readonly stream: Readable;
  algorithms = nothingToRead;
  readonly sink: DirectSink;
  readonly facade: object;
  /** Nothing once no method of the source runs any more. */
  #source: DirectSource | undefined;
  #close = Deferral.Idle;
  #flush = Deferral.Idle;
  #closeReason: unknown = undefined;
  isClosed = false;
  #isPulling = false;
  /** A read came while an async `pull()` was running. */
  #pullsAgain = false;
  #isFlushArmed = false;
  /** Written before the end, and nobody was reading: the next read gets it. */
  #lastChunk: Uint8Array | undefined = undefined;
  /** For a consumer of the whole stream: an async `pull()` that ends without `close()` closes the stream. */
  closesAfterPull = false;
  declare readonly isByteController: false;
  declare readonly queueLength: 0;
  static {
    defineMember(this.prototype, "isByteController", false);
    defineMember(this.prototype, "queueLength", 0);
  }

  constructor(stream: Readable, source: DirectSource | undefined, sink: DirectSink) {
    this.stream = stream;
    this.#source = source;
    this.sink = sink;
    this.facade = bindMethods(controllerMethods, this);
    stream.controller = this;
    stream.answersFirstReadLast = true;
  }

  /** The source has ended the stream, or will have once `pull()` returns. Its calls do nothing any more. */
  get isEnding(): boolean {
    return this.isClosed || this.#close === Deferral.Called;
  }

  get refusesReads(): boolean {
    return this.#lastChunk === undefined && (this.isClosed || this.#close !== Deferral.Idle);
  }

  get #isReadable(): boolean {
    return this.stream.state === "readable";
  }

  get #hasBufferedBytes(): boolean {
    return this.sink instanceof ByteSink && !this.sink.isEmpty;
  }

  #forgetSource(): void {
    this.#source = undefined;
    this.#closeReason = undefined;
    forgetSource(this.stream);
  }

  /** The first waiting read, if a program waits for it with a promise. Such a read settles before the stream does. */
  #takeFirstPromise(): ReadRequest | undefined {
    const { reader } = this.stream;
    return reader?.requests.first instanceof PromiseRequest ? reader.requests.shift() : undefined;
  }

  pullSteps(request: ReadRequest): void {
    const { stream } = this;
    if (this.#lastChunk !== undefined) {
      const chunk = this.#lastChunk;
      this.#lastChunk = undefined;
      request.chunk(chunk);
      closeIfReadable(stream);
      return;
    }
    if (!this.#isReadable || this.refusesReads) {
      request.close();
      return;
    }
    if (this.#isPulling) {
      stream.reader!.requests.push(request);
      this.#pullsAgain = true;
      this.flush();
      return;
    }
    const waitsWithPromise = request instanceof PromiseRequest;
    if (!waitsWithPromise) stream.reader!.requests.push(request);
    const { error, closes, flushes } = this.#pull();
    if (error !== undefined) {
      this.error(error.thrown);
      if (waitsWithPromise) request.error(error.thrown);
      return;
    }
    if (!this.#isReadable) {
      if (!waitsWithPromise) return;
      if (stream.state === "errored") request.error(stream.storedError);
      else request.close();
      return;
    }
    if (waitsWithPromise) {
      if (stream.reader === undefined) request.close();
      else stream.reader.requests.push(request);
    }
    if (closes) this.#closeAfterPull();
    else if (flushes || this.#hasBufferedBytes) this.flush();
  }

  /**
   * Calls `pull()` once. What it writes for a read with a promise is one chunk, whatever it flushes: such a read waits
   * outside of the queue until `pull()` has returned.
   */
  #pull(): { error: { readonly thrown: unknown } | undefined; closes: boolean; flushes: boolean } {
    this.#close = this.#flush = Deferral.Pulling;
    this.#isPulling = true;
    let error: { readonly thrown: unknown } | undefined;
    let result: unknown;
    try {
      const source = this.#source;
      if (source === undefined) $throwTypeError("underlyingSource.pull is not a function");
      result = source.pullFor(this.stream, this.facade);
    } catch (thrown) {
      error = { thrown };
    }
    const closes = (this.#close as Deferral) === Deferral.Called;
    const flushes = (this.#flush as Deferral) === Deferral.Called;
    this.#close = this.#flush = Deferral.Idle;
    if ($isPromise(result)) {
      react(
        result,
        () => this.#pullEnded(),
        reason => this.#pullFailed(reason),
      );
    } else {
      this.#isPulling = false;
    }
    return { error, closes, flushes };
  }

  #closeAfterPull(): void {
    const reason = this.#closeReason;
    this.#closeReason = undefined;
    this.close(reason);
  }

  #pullFailed(reason: unknown): void {
    this.#isPulling = false;
    this.error(reason);
  }

  #pullEnded(): void {
    if (this.isClosed || !this.#isReadable) {
      this.#isPulling = this.#pullsAgain = false;
      return;
    }
    this.#guard(() => {
      try {
        this.flush();
      } finally {
        this.#isPulling = false;
      }
      if (this.closesAfterPull) {
        this.#pullsAgain = false;
        if (!this.isClosed) this.close(undefined);
        return;
      }
      while (this.#pullsAgain && !this.isClosed && !this.#isPulling && readRequestCount(this.stream) > 0) {
        this.#pullsAgain = false;
        const { error, closes, flushes } = this.#pull();
        if (error !== undefined) {
          this.error(error.thrown);
          return;
        }
        if (closes) {
          this.#closeAfterPull();
          return;
        }
        if (this.#isPulling) {
          if (flushes || this.#hasBufferedBytes) this.flush();
          return;
        }
        this.#isPulling = true;
        try {
          this.flush();
        } finally {
          this.#isPulling = false;
        }
      }
      this.#pullsAgain = false;
    });
  }

  /** For what runs in a job of its own: an error fails the stream. If that has ended already, it is reported. */
  #guard(job: () => void): void {
    try {
      job();
    } catch (error) {
      if (!this.error(error)) throw error;
    }
  }

  write(chunk: unknown): unknown {
    const written = this.sink.write(chunk);
    if (this.sink instanceof ByteSink && !this.#isFlushArmed && this.#flush !== Deferral.Pulling) {
      this.#isFlushArmed = true;
      native.nextTick(flushAtEndOfTick, this);
    }
    return written;
  }

  /** What was written outside of `pull()` reaches a waiting reader at the end of the tick. */
  flushAtEndOfTick(): void {
    this.#isFlushArmed = false;
    if (!this.isClosed) this.#guard(() => this.flush());
  }

  flush(): void {
    if (this.isClosed || this.stream.reader === undefined) return;
    const waiting = readRequestCount(this.stream);
    if (waiting === 0) {
      if (this.#flush === Deferral.Pulling) this.#flush = Deferral.Called;
      return;
    }
    const chunk = this.sink.take();
    if (chunk === undefined) return;
    if (this.#isPulling && waiting > 1) this.#pullsAgain = true;
    fulfillRequest(this.stream, false, chunk, false);
  }

  /** `end()` and `close(reason)`. With a reason the source has failed. */
  close(reason: unknown): void {
    if (!this.#isReadable) return;
    if (this.#close !== Deferral.Idle) {
      this.#close = Deferral.Called;
      this.#closeReason = reason;
      return;
    }
    if (this.isClosed) return;
    if (reason) {
      this.error(reason);
      return;
    }
    this.isClosed = true;
    const source = this.#source;
    this.#forgetSource();
    this.#finish(this.sink.end());
    source?.close(reason);
  }

  #finish(chunk: Uint8Array | undefined): void {
    const { stream } = this;
    if (chunk === undefined) {
      this.#takeFirstPromise()?.close();
    } else if (readRequestCount(stream) > 0) {
      fulfillRequest(stream, false, chunk, false);
    } else {
      this.#lastChunk = chunk;
      return;
    }
    closeIfReadable(stream);
  }

  /** Returns whether a read or the stream got the error. */
  error(reason: unknown): boolean {
    const { stream, sink } = this;
    const wasClosed = this.isClosed;
    this.isClosed = true;
    const source = this.#source;
    this.#forgetSource();
    if (sink instanceof ByteSink) sink.settlePendingWrite(false);
    const isDelivered = this.#isReadable;
    if (isDelivered) {
      this.#takeFirstPromise()?.error(reason);
      failStream(stream, reason);
    }
    if (wasClosed) return isDelivered;
    sink.fail(reason);
    source?.close(reason);
    return isDelivered;
  }

  cancelSteps(reason: unknown): Promise<unknown> {
    const { sink } = this;
    const source = this.#source;
    this.isClosed = true;
    this.#lastChunk = undefined;
    if (sink instanceof ByteSink) {
      sink.settlePendingWrite(false);
      sink.fail();
    }
    const cancelled = source === undefined ? resolvedWith(undefined) : source.cancel(this.stream, reason);
    this.#forgetSource();
    return cancelled;
  }

  releaseSteps(): void {}

  drainInto(): number {
    return 1;
  }
}

const flushAtEndOfTick = (controller: DirectController): void => controller.flushAtEndOfTick();

/** Own functions that a program can take off the object. */
function bindMethods<T>(methods: Record<string, Function>, self: T): object {
  const object = create(null);
  for (const name in methods) {
    const method = methods[name]!;
    object[name] =
      name === "end"
        ? streams.bind.$call(method, undefined, self, undefined)
        : streams.bind.$call(method, undefined, self);
  }
  return object;
}

/** What the source calls on its controller. `end(anything)` is a clean `close()`. */
const controllerMethods = {
  __proto__: null as any,
  write(controller: DirectController, chunk: unknown): unknown {
    return controller.isEnding ? 0 : controller.write(chunk);
  },
  end(controller: DirectController, reason: unknown): void {
    closeOrFail(controller, reason);
  },
  close(controller: DirectController, reason: unknown): void {
    closeOrFail(controller, reason);
  },
  /** `flush(true)` waits until a reader has taken what is there. */
  flush(controller: DirectController): Promise<number | false> | undefined {
    if (controller.isEnding) return undefined;
    controller.flush();
    return arguments[1] && controller.sink instanceof ByteSink ? controller.sink.pendingWrite : undefined;
  },
  error(controller: DirectController, reason: unknown): void {
    if (!controller.isEnding) controller.error(reason);
  },
};

/** A `close()` that fails half way fails the stream, so that a read settles. The one who called it gets the error too. */
function closeOrFail(controller: DirectController, reason: unknown): void {
  if (controller.isEnding) return;
  try {
    controller.close(reason);
  } catch (error) {
    controller.error(error);
    throw error;
  }
}

/** The source of a stream that nothing has started or read yet. */
const pendingDirectSource = (stream: Readable): DirectSource | undefined =>
  stream.lazySource instanceof DirectSource ? stream.lazySource : undefined;

export default {
  native,
  DirectSource,
  DirectController,
  TextSink,
  ArraySink,
  bindMethods,
  pendingDirectSource,
};
