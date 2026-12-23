/** ReadableStreamPipeTo */
import type { ReadRequest } from "./readable";

const { native, noop, resolvedWith, isPending } =
  require("internal/webstreams/shared") as typeof import("./shared").default;
const { acquireReader, cancelStream } = require("internal/webstreams/readable") as typeof import("./readable").default;
const { Writer, isClosing, abortStream } =
  require("internal/webstreams/writable") as typeof import("./writable").default;

const { react, defer } = native;

type Readable = InstanceType<typeof import("./readable").default.Readable>;
type Writable = InstanceType<typeof import("./writable").default.Writable>;

export interface PipeOptions {
  readonly preventAbort: boolean;
  readonly preventCancel: boolean;
  readonly preventClose: boolean;
  readonly signal: AbortSignal | undefined;
}

/** Between "shutdown" and "finalize". */
interface Shutdown {
  /** Nothing: there is no action to wait for. An action that gives nothing ends the pipe by itself. */
  readonly action: (() => Promise<unknown> | void) | undefined;
  /** Whether the pipe fails with `error`, which can be `undefined`. */
  readonly hasError: boolean;
  readonly error: unknown;
}

let waitForWrites: (pipe: Pipe) => void;
let writeChunk: (request: { readonly pipe: Pipe; readonly written: Promise<void> }, chunk: unknown) => void;

class Pipe {
  readonly source: Readable;
  readonly destination: Writable;
  readonly #options: PipeOptions;
  readonly #reader: ReturnType<typeof acquireReader>;
  readonly #writer: InstanceType<typeof Writer>;
  readonly promise = $newPromise<void>();
  #abortAlgorithm = 0;
  #shutdown: Shutdown | undefined = undefined;
  #isActing = false;
  #isFinished = false;
  #isReading = false;
  /** The last write. Shutting down waits for it. */
  #currentWrite: Promise<void> | undefined = undefined;

  constructor(source: Readable, destination: Writable, options: PipeOptions) {
    this.source = source;
    this.destination = destination;
    this.#options = options;
    this.#reader = acquireReader(source);
    this.#writer = new Writer(destination);
    source.isDisturbed = true;
  }

  start(): void {
    const { signal } = this.#options;
    if (signal !== undefined) {
      if (native.isAborted(signal)) {
        this.#abort(native.abortReason(signal));
        return;
      }
      this.#abortAlgorithm = native.addAbortAlgorithm(signal, reason => this.#abort(reason));
    }
    react(
      this.#reader.closedPromise,
      () => this.#checkSourceClosed(),
      () => this.#checkSourceErrored(),
    );
    react(
      this.#writer.closedPromise,
      () => this.#checkDestinationClosed(),
      () => this.#checkDestinationErrored(),
    );
    this.#checkSourceErrored();
    this.#checkDestinationErrored();
    this.#checkSourceClosed();
    this.#checkDestinationClosed();
    this.#step();
  }

  /** Errors must be propagated forward. */
  #checkSourceErrored(): void {
    const { state, storedError } = this.source;
    if (state !== "errored") return;
    this.#shutDown(
      this.#options.preventAbort ? undefined : () => abortStream(this.destination, storedError),
      true,
      storedError,
    );
  }

  /** Errors must be propagated backward. */
  #checkDestinationErrored(): void {
    const { state, storedError } = this.destination;
    if (state !== "errored") return;
    this.#shutDown(
      this.#options.preventCancel ? undefined : () => cancelStream(this.source, storedError),
      true,
      storedError,
    );
  }

  /** Closing must be propagated forward. */
  #checkSourceClosed(): void {
    if (this.source.state !== "closed") return;
    this.#shutDown(
      this.#options.preventClose ? undefined : () => this.#writer.closeWithErrorPropagation(),
      false,
      undefined,
    );
  }

  /** Closing must be propagated backward. */
  #checkDestinationClosed(): void {
    if (this.#shutdown !== undefined || (!isClosing(this.destination) && this.destination.state !== "closed")) return;
    const error = $makeTypeError("The destination WritableStream closed before all of the data could be piped to it");
    this.#shutDown(this.#options.preventCancel ? undefined : () => cancelStream(this.source, error), true, error);
  }

  #abort(reason: unknown): void {
    const { preventAbort, preventCancel } = this.#options;
    const action = preventAbort && preventCancel ? undefined : () => this.#abortBoth(reason);
    this.#shutDown(action, true, reason);
  }

  /**
   * Starts both, then waits for both: the last one that succeeds ends the pipe with `reason`, the first one that fails
   * ends it with its own error.
   */
  #abortBoth(reason: unknown): void {
    const { preventAbort, preventCancel } = this.#options;
    const { destination, source } = this;
    let aborted: Promise<unknown> | undefined;
    let cancelled: Promise<unknown> | undefined;
    if (!preventAbort) {
      aborted = destination.state === "writable" ? abortStream(destination, reason) : resolvedWith(undefined);
    }
    if (!preventCancel) {
      cancelled = source.state === "readable" ? cancelStream(source, reason) : resolvedWith(undefined);
    }
    let left = +!preventAbort + +!preventCancel;
    const didEnd = () => {
      if (--left === 0) this.#finish(true, reason);
    };
    const didFail = (error: unknown) => {
      if (!this.#isFinished) this.#finish(true, error);
    };
    if (aborted !== undefined) react(aborted, didEnd, didFail);
    if (cancelled !== undefined) react(cancelled, didEnd, didFail);
  }

  /** "Shutdown", and "shutdown with an action". Only the first counts. */
  #shutDown(action: Shutdown["action"], hasError: boolean, error: unknown): void {
    if (this.#shutdown !== undefined) return;
    this.#shutdown = { action, hasError, error };
    const { destination } = this;
    if (destination.state !== "writable" || isClosing(destination)) this.#act();
    else if (this.#currentWrite !== undefined && isPending(this.#currentWrite)) this.#waitForWrites();
    else defer(waitForWrites, this);
  }

  static {
    waitForWrites = pipe => pipe.#waitForWrites();
    writeChunk = (request, chunk) => request.pipe.#write(request.written, chunk);
  }

  /** Looks at the current write each time: a chunk that was read before the shutdown can start one more. */
  #waitForWrites(): void {
    const write = this.#currentWrite;
    if (write !== undefined && isPending(write)) {
      const wait = () => this.#waitForWrites();
      react(write, wait, wait);
    } else {
      this.#act();
    }
  }

  #act(): void {
    if (this.#isFinished || this.#isActing) return;
    this.#isActing = true;
    const { action, hasError, error } = this.#shutdown!;
    if (action === undefined) {
      this.#finish(hasError, error);
      return;
    }
    const pending = action();
    if (pending === undefined) return;
    react(
      pending,
      () => this.#finish(hasError, error),
      failure => this.#finish(true, failure),
    );
  }

  /** "Finalize" */
  #finish(hasError: boolean, error: unknown): void {
    this.#isFinished = true;
    if (this.#abortAlgorithm !== 0) native.removeAbortAlgorithm(this.#options.signal!, this.#abortAlgorithm);
    this.#writer.release();
    this.#reader.release();
    if (hasError) $rejectPromise(this.promise, error);
    else $resolvePromise(this.promise, undefined);
  }

  /** One turn of the loop: waits for the destination, then reads one chunk. */
  #step(): void {
    if (this.#shutdown !== undefined || this.#isReading) return;
    const { desiredSize } = this.#writer;
    if (desiredSize === null) return;
    if (desiredSize <= 0) {
      this.#stepWhenReady();
      return;
    }
    this.#isReading = true;
    this.#reader.read(new PipeRequest(this));
  }

  #stepWhenReady(): void {
    react(this.#writer.ready, () => this.#step(), noop);
  }

  #track(write: Promise<void>): void {
    this.#currentWrite = write;
    react(write, noop, noop);
  }

  /** The chunk is written in a microtask, so that `enqueue()` of the source never calls the sink. */
  didRead(chunk: unknown): void {
    this.#isReading = false;
    if (this.#isFinished) return;
    const written = $newPromise<void>();
    defer(writeChunk, { pipe: this, written }, chunk);
    this.#track(written);
    if (this.#shutdown === undefined) this.#stepWhenReady();
  }

  didClose(): void {
    this.#isReading = false;
    this.#checkSourceClosed();
  }

  didFail(): void {
    this.#isReading = false;
    this.#checkSourceErrored();
  }

  /** Writes the chunk, and what else is queued in the source as long as the destination takes it. */
  #write(written: Promise<void>, chunk: unknown): void {
    if (this.#isFinished) {
      $resolvePromise(written, undefined);
      return;
    }
    react(
      this.#writer.write(chunk),
      () => $resolvePromise(written, undefined),
      error => $rejectPromise(written, error),
    );
    while (!this.#isFinished && this.#shutdown === undefined) {
      const { desiredSize } = this.#writer;
      if (desiredSize === null || desiredSize <= 0 || !this.#reader.canTake()) return;
      const next = this.#reader.take();
      if (this.#isFinished) return;
      this.#track(this.#writer.write(next));
    }
  }
}

class PipeRequest implements ReadRequest {
  next: ReadRequest | undefined = undefined;
  readonly #pipe: Pipe;

  constructor(pipe: Pipe) {
    this.#pipe = pipe;
  }

  get awaited(): Promise<void> {
    return this.#pipe.promise;
  }

  chunk(chunk: unknown): void {
    this.#pipe.didRead(chunk);
  }

  close(): void {
    this.#pipe.didClose();
  }

  error(): void {
    this.#pipe.didFail();
  }
}

export default function pipe(source: Readable, destination: Writable, options: PipeOptions): Promise<void> {
  const operation = new Pipe(source, destination, options);
  operation.start();
  return operation.promise;
}
