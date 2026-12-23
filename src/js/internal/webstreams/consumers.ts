/**
 * What reads a stream to its end: `text()`, `json()`, `bytes()` and the others of a stream, of `Bun.readableStreamTo*`
 * and of a body. A native source that nobody has started gives the result itself, no reader and no chunk is made.
 */
import type { ReadRequest } from "./readable";

/** What glue/streams_bun.c does for the results. */
export interface ConsumerBinding {
  /** `JSON.parse` of the engine, whatever the program has made of it. */
  parseJSON(text: string): unknown;
  /** Gives a Blob of a body its type and what Rust knew about the bytes. */
  finishBodyBlob(blob: Blob, contentType: unknown, facts: number): void;
  /** A new `Bun.ArrayBufferSink`. */
  createArrayBufferSink(): Bun.ArrayBufferSink;
}

const native = $cpp("glue/streams_bun.c", "createConsumerBinding") as ConsumerBinding;
const {
  native: streams,
  resolvedWith,
  rejectedWith,
  markAsHandled,
  chain,
  defineMember,
} = require("internal/webstreams/shared") as typeof import("./shared").default;
const {
  isLocked,
  closeIfReadable,
  hasPendingNativeSource,
  wasTakenAsBody,
  cancelStream,
  failStream,
  startLazySource,
  acquireReader,
  notAttached,
  PromiseRequest,
} = require("internal/webstreams/readable") as typeof import("./readable").default;
const {
  native: { concatenate, textOf, fulfill },
  DirectController,
  TextSink,
  ArraySink,
  bindMethods,
  pendingDirectSource,
} = require("internal/webstreams/direct") as typeof import("./direct").default;

const { react, defer } = streams;

type Readable = InstanceType<typeof import("./readable").default.Readable>;
type DefaultReader = InstanceType<typeof import("./readable").default.DefaultReader>;
type DirectSource = InstanceType<typeof import("./direct").default.DirectSource>;

/** A promise that has `value` itself, whatever `then` it has: Bun fulfills there. */
function fulfilledWith<T>(value: T): Promise<T> {
  const promise = $newPromise<T>();
  fulfill(promise, value);
  return promise;
}

/** Nothing: the stream can be read. A stream that a body consumed is locked too, but it was used. */
function errorIfUnusable(stream: Readable): Error | undefined {
  if (wasTakenAsBody(stream) || (stream.isDisturbed && !isLocked(stream))) {
    return $ERR_INVALID_STATE_TypeError("ReadableStream has already been used");
  }
  return isLocked(stream) ? $ERR_INVALID_STATE_TypeError("ReadableStream is locked") : undefined;
}

/** The result of `method` of a native source that nothing has started. Nothing: the stream has to be read. */
function readNatively(
  stream: Readable,
  method: "arrayBuffer" | "blob" | "bytes" | "json" | "text",
): Promise<unknown> | undefined {
  if (!hasPendingNativeSource(stream) || stream.native!.isText) return undefined;
  const handle = stream.native!.handle as any;
  const read = handle[method];
  if (!$isCallable(read)) return undefined;
  const result = read.$call(handle);
  stream.isDisturbed = true;
  stream.lazySource = undefined;
  if (!$isPromise(result)) {
    stream.isLockedWithoutReader = true;
    return result;
  }
  if ($peekPromiseStatus(result) === 1) {
    closeIfReadable(stream);
    return result;
  }
  stream.isLockedWithoutReader = true;
  return chain(
    result,
    value => {
      stream.isLockedWithoutReader = false;
      closeIfReadable(stream);
      return value;
    },
    error => {
      stream.isLockedWithoutReader = false;
      markAsHandled(cancelStream(stream, error));
      throw error;
    },
  );
}

const takeChunk = (pump: ArrayPump, chunk: unknown): void => pump.take(chunk);
const endPump = (pump: ArrayPump): void => pump.end();
const failPump = (pump: ArrayPump, reason: unknown): void => pump.fail(reason);

/** Collects the chunks of a stream with a queue. It takes the whole queue at a time, and is its own read request. */
class ArrayPump implements ReadRequest {
  next: ReadRequest | undefined = undefined;
  readonly #reader: DefaultReader;
  readonly #chunks: unknown[] = [];
  readonly result = $newPromise<unknown[]>();
  declare readonly awaited: undefined;
  static {
    defineMember(this.prototype, "awaited", undefined);
  }

  constructor(reader: DefaultReader) {
    this.#reader = reader;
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
    $arrayPush(this.#chunks, chunk);
    try {
      this.run();
    } catch (error) {
      this.fail(error);
    }
  }

  /** Throws the error of the stream. */
  run(): void {
    if (this.#isAtEnd()) this.end();
  }

  /** Empties the queue, then waits for the next chunk unless the stream has ended. */
  #isAtEnd(): boolean {
    const { stream } = this.#reader;
    if (stream === undefined) throw notAttached();
    stream.isDisturbed = true;
    while (true) {
      if (stream.state === "errored") throw stream.storedError;
      const controller = stream.controller!;
      if (controller.queueLength > 0) {
        controller.drainInto(this.#chunks);
      } else if (stream.state === "closed") {
        return true;
      } else {
        controller.pullSteps(this);
        return false;
      }
    }
  }

  end(): void {
    fulfill(this.result, this.#chunks);
    if (this.#reader.stream !== undefined) this.#reader.release();
  }

  fail(reason: unknown): void {
    $rejectPromise(this.result, reason);
    if (this.#reader.stream !== undefined) this.#reader.release();
  }
}

/** The same with `readMany()`, for a stream without a queue: a direct one, or one without a controller. */
function collectMany(reader: DefaultReader, chunks: unknown[], batch: any): unknown[] | Promise<unknown[]> {
  while (!$isPromise(batch)) {
    const { value, done } = batch;
    for (let i = 0; i < value.length; i++) $arrayPush(chunks, value[i]);
    if (done) {
      reader.release();
      return chunks;
    }
    batch = reader.readMany();
  }
  return chain(
    batch,
    next => collectMany(reader, chunks, next),
    error => {
      if (reader.stream !== undefined) reader.release();
      throw error;
    },
  );
}

/** A stream that has failed before stays locked. */
function collect(stream: Readable): Promise<unknown[]> {
  try {
    startLazySource(stream);
    const reader = acquireReader(stream);
    if (stream.controller === undefined || stream.controller instanceof DirectController) {
      const chunks = collectMany(reader, [], reader.readMany());
      return $isPromise(chunks) ? chunks : fulfilledWith(chunks);
    }
    const pump = new ArrayPump(reader);
    pump.run();
    return pump.result;
  } catch (error) {
    return rejectedWith(error);
  }
}

/** `convert(value)` once `promise` has its value: at once if it has it already. */
function convertResult<T, U>(promise: Promise<T>, convert: (value: T) => U): Promise<U> {
  if ($peekPromiseStatus(promise) !== 1) return chain(promise, convert as (value: unknown) => unknown);
  try {
    return fulfilledWith(convert($peekPromiseSettledValue(promise) as T));
  } catch (error) {
    return rejectedWith(error);
  }
}

/** Reads a direct stream that nothing has started, until its source closes it. The sink has the result. */
function consumeDirect(
  stream: Readable,
  source: DirectSource,
  sink: InstanceType<typeof TextSink> | InstanceType<typeof ArraySink>,
): Promise<any> {
  try {
    stream.lazySource = undefined;
    const controller = new DirectController(stream, source, sink);
    controller.closesAfterPull = true;
    const reader = acquireReader(stream);
    const readUntilEnd = (): unknown => {
      if (stream.state === "readable") {
        const read = $newPromise<IteratorResult<unknown>>();
        reader.read(new PromiseRequest(read));
        return chain(read, ({ done }) => (done ? release() : readUntilEnd()));
      }
      return release();
    };
    const release = (): Promise<unknown> => {
      if (reader.stream !== undefined) reader.release();
      return sink.result;
    };
    return resolvedWith(readUntilEnd());
  } catch (error) {
    return rejectedWith(error);
  }
}

/** The sink that `pull()` of a direct stream gets when somebody wants all bytes. `pull()` runs once. */
class OneShotSink {
  readonly #stream: Readable;
  #source: DirectSource | undefined;
  readonly #sink = native.createArrayBufferSink();
  readonly #result = $newPromise<any>();
  #isClosed = false;
  #isInPull = false;

  constructor(stream: Readable, source: DirectSource, asUint8Array: boolean) {
    this.#stream = stream;
    this.#source = source;
    stream.lazySource = undefined;
    stream.isLockedWithoutReader = true;
    stream.isDisturbed = true;
    this.#sink.start({ highWaterMark: stream.highWaterMark, asUint8Array });
  }

  run(source: DirectSource): Promise<any> {
    const stream = this.#stream;
    const result = this.#result;
    let pulled: unknown;
    this.#isInPull = true;
    try {
      pulled = source.pull(bindMethods(oneShotMethods, this));
    } catch (error) {
      this.#isInPull = false;
      stream.isLockedWithoutReader = false;
      if (stream.state === "readable") failStream(stream, error);
      markAsHandled(result);
      return rejectedWith(error);
    }
    this.#isInPull = false;
    if ($isPromise(pulled)) {
      react(
        pulled,
        () => this.#pullEnded(),
        error => this.#fail(error),
      );
      if ($peekPromiseStatus(result) === 0) return result;
    }
    this.#unlockAndClose();
    return result;
  }

  #unlockAndClose(): void {
    this.#stream.isLockedWithoutReader = false;
    closeIfReadable(this.#stream);
  }

  #pullEnded(): void {
    try {
      this.close(undefined);
      this.#unlockAndClose();
    } catch (error) {
      this.#fail(error);
    }
  }

  #fail(error: unknown): void {
    if ($peekPromiseStatus(this.#result) !== 0) return;
    const stream = this.#stream;
    stream.isLockedWithoutReader = false;
    if (stream.state === "readable") failStream(stream, error);
    $rejectPromise(this.#result, error);
  }

  write(chunk: any): unknown {
    return this.#isClosed ? undefined : this.#sink.write(chunk);
  }

  flush(): number | undefined {
    return this.#isClosed ? undefined : 0;
  }

  /** With a reason the source has failed, and so does the consumer. */
  close(reason: unknown): void {
    if (this.#isClosed) return;
    this.#isClosed = true;
    const source = this.#source;
    this.#source = undefined;
    source?.close(reason);
    const bytes = this.#sink.end();
    if ($peekPromiseStatus(this.#result) !== 0) return;
    if (reason) {
      this.#fail(reason);
      return;
    }
    if (!this.#isInPull) this.#unlockAndClose();
    fulfill(this.#result, bytes);
  }
}

const oneShotMethods = {
  __proto__: null as any,
  start(_sink: OneShotSink): void {},
  write(sink: OneShotSink, chunk: unknown): unknown {
    return sink.write(chunk);
  },
  end(sink: OneShotSink, reason: unknown): void {
    sink.close(reason);
  },
  close(sink: OneShotSink, reason: unknown): void {
    sink.close(reason);
  },
  flush(sink: OneShotSink): number | undefined {
    return sink.flush();
  },
};

const consumeOnce = (stream: Readable, source: DirectSource, asUint8Array: boolean): Promise<any> =>
  new OneShotSink(stream, source, asUint8Array).run(source);

function toText(stream: Readable): unknown {
  const source = pendingDirectSource(stream);
  if (source !== undefined) return consumeDirect(stream, source, new TextSink());
  const error = errorIfUnusable(stream);
  if (error !== undefined) return rejectedWith(error);
  return readNatively(stream, "text") ?? convertResult(collect(stream), textOf);
}

function toArray(stream: Readable): Promise<unknown[]> {
  const source = pendingDirectSource(stream);
  if (source !== undefined) return consumeDirect(stream, source, new ArraySink());
  const error = errorIfUnusable(stream);
  return error === undefined ? collect(stream) : rejectedWith(error);
}

function toArrayBuffer(stream: Readable): unknown {
  const source = pendingDirectSource(stream);
  if (source !== undefined) return consumeOnce(stream, source, false);
  const error = errorIfUnusable(stream);
  if (error !== undefined) return rejectedWith(error);
  return readNatively(stream, "arrayBuffer") ?? convertResult(collect(stream), concatenate);
}

function toBytes(stream: Readable): unknown {
  const source = pendingDirectSource(stream);
  if (source !== undefined) return consumeOnce(stream, source, true);
  const error = errorIfUnusable(stream);
  if (error !== undefined) return rejectedWith(error);
  return readNatively(stream, "bytes") ?? convertResult(collect(stream), chunks => new Uint8Array(concatenate(chunks)));
}

function toJSON(stream: Readable): unknown {
  const error = errorIfUnusable(stream);
  if (error !== undefined) return rejectedWith(error);
  const result = readNatively(stream, "json");
  if (result !== undefined) return result;
  const text = toText(stream);
  return $isPromise(text) ? convertResult(text as Promise<string>, native.parseJSON) : text;
}

function toBlob(stream: Readable): unknown {
  const error = errorIfUnusable(stream);
  if (error !== undefined) return rejectedWith(error);
  return readNatively(stream, "blob") ?? chain(toArray(stream), chunks => new Blob(chunks));
}

const blobOf = (stream: Readable): Promise<unknown> => {
  const blob = toBlob(stream);
  return $isPromise(blob) ? blob : resolvedWith(blob);
};

const toFormData = (stream: Readable, contentType: unknown): Promise<FormData> =>
  chain(blobOf(stream), blob => {
    const { from } = FormData as any;
    if (!$isCallable(from)) $throwTypeError("FormData.from is not a function");
    return from.$call(FormData, blob, contentType);
  });

/** `blob()` of a Request or a Response. */
const toBodyBlob = (stream: Readable, contentType: unknown): Promise<Blob> =>
  chain(blobOf(stream), blob => {
    native.finishBodyBlob(blob, contentType, stream.bodyFacts);
    return blob;
  });

export default { toText, toArray, toArrayBuffer, toBytes, toJSON, toBlob, toFormData, toBodyBlob };
