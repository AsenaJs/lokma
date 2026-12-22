/**
 * A body made of an async iterable or an async generator function: a direct stream that writes what the iterator gives.
 * `ReadableStream.from()` is another thing, with a queue and the rules of the standard.
 */
const {
  native: streams,
  resolvedWith,
  markAsHandled,
} = require("internal/webstreams/shared") as typeof import("./shared").default;
const { Readable } = require("internal/webstreams/readable") as typeof import("./readable").default;
const { native, DirectSource } = require("internal/webstreams/direct") as typeof import("./direct").default;

const { react } = streams;

/** The controller of a direct stream, or a native sink. */
interface Writer {
  write?(chunk: unknown): unknown;
  flush?(waits: boolean): unknown;
  end?(): unknown;
}

function callIfPresent(object: any, name: string, argument?: unknown): unknown {
  const method = object[name];
  return $isCallable(method)
    ? arguments.length > 2
      ? method.$call(object, argument)
      : method.$call(object)
    : undefined;
}

/** One run through an iterator. */
class IterableSource {
  /** Nothing: it has ended, failed or been closed. No method of it is called any more. */
  #iterator: any;
  #writer: Writer | undefined = undefined;
  /** What each `pull()` returns while the iterator runs. */
  #pulled: Promise<void> | undefined = undefined;
  #isCancelled = false;
  #isDone = false;

  constructor(iterator: object) {
    this.#iterator = iterator;
  }

  pull(writer: Writer): Promise<void> | undefined {
    if (this.#isDone || this.#isCancelled) return undefined;
    if ($isObject(writer)) this.#writer = writer;
    if (this.#pulled !== undefined) return this.#pulled;
    const pulled = (this.#pulled = $newPromise<void>());
    this.#guard(() => this.#run());
    return pulled;
  }

  /** The iterator is closed whatever the reason is. The one who cancels waits for its `return()`. */
  cancel(): Promise<unknown> | undefined {
    this.#isCancelled = true;
    this.#settle();
    return this.#closeIterator();
  }

  close(): void {
    this.#isCancelled = true;
    this.#closeAndSettle();
  }

  #settle(failure?: { readonly error: unknown }): void {
    this.#isDone = true;
    const pulled = this.#pulled;
    this.#pulled = undefined;
    if (pulled === undefined) return;
    if (failure === undefined) $resolvePromise(pulled, undefined);
    else $rejectPromise(pulled, failure.error);
  }

  /** Whatever the run throws is the error of the stream. If its handling throws too, that is. */
  #guard(job: () => void): void {
    try {
      try {
        job();
      } catch (error) {
        this.#fail(error);
      }
    } catch (error) {
      this.#iterator = undefined;
      this.#settle({ error });
    }
  }

  #closeIterator(): Promise<unknown> | undefined {
    const iterator = this.#iterator;
    if (iterator === undefined) return undefined;
    this.#iterator = undefined;
    const method = iterator.return;
    return $isCallable(method) ? resolvedWith(method.$call(iterator)) : undefined;
  }

  #closeAndSettle(): void {
    const closed = this.#closeIterator();
    if (closed === undefined) {
      this.#settle();
      return;
    }
    react(
      closed,
      () => this.#settle(),
      error => this.#guardUnlessDone(() => this.#fail(error)),
    );
  }

  #guardUnlessDone(job: () => void): void {
    if (!this.#isDone) this.#guard(job);
  }

  /** The iterator is closed first. Who cancels meanwhile does not hear of the error. */
  #fail(error: unknown): void {
    const settle = () => this.#settle(this.#isCancelled ? undefined : { error });
    const closed = this.#closeIterator();
    if (closed === undefined) settle();
    else react(markAsHandled(closed), settle, settle);
  }

  #end(): void {
    const writer = this.#writer;
    const ended = writer === undefined ? undefined : callIfPresent(writer, "end");
    if (!$isPromise(ended)) {
      this.#closeAndSettle();
      return;
    }
    react(
      ended,
      () => this.#guard(() => this.#closeAndSettle()),
      error => this.#guardUnlessDone(() => this.#fail(error)),
    );
  }

  /** Goes on as long as `next()` has its result at once. */
  #run(): void {
    while (!this.#isDone) {
      if (this.#isCancelled) {
        this.#closeAndSettle();
        return;
      }
      const iterator = this.#iterator;
      if (iterator === undefined) {
        this.#settle();
        return;
      }
      const next = this.#next(iterator);
      if (next === undefined) {
        this.#closeAndSettle();
        return;
      }
      const status = $peekPromiseStatus(next);
      if (status === 0) {
        react(
          next,
          result =>
            this.#guardUnlessDone(() => {
              if (this.#isCancelled) this.#closeAndSettle();
              else if (this.#take(result)) this.#run();
            }),
          error => this.#guardUnlessDone(() => this.#iteratorFailed(error)),
        );
        return;
      }
      const result = $peekPromiseSettledValue(next);
      if (status === 2) {
        markAsHandled(next);
        this.#iteratorFailed(result);
        return;
      }
      if (!this.#take(result)) return;
    }
  }

  #iteratorFailed(error: unknown): void {
    this.#iterator = undefined;
    this.#fail(error);
  }

  /** Nothing: the stream was cancelled in the meantime. */
  #next(iterator: any): Promise<unknown> | undefined {
    try {
      const { next } = iterator;
      if (this.#isCancelled) return undefined;
      if (!$isCallable(next)) $throwTypeError("iterator.next is not a function");
      const result = next.$call(iterator, this.#writer);
      if (this.#isCancelled) return undefined;
      return $isPromise(result) ? result : resolvedWith(result);
    } catch (error) {
      this.#iterator = undefined;
      throw error;
    }
  }

  /** Writes the value of a result. Returns whether to ask for the next one now. The value of the last result is no chunk. */
  #take(result: any): boolean {
    let isDone: boolean;
    let value: unknown;
    try {
      if (!$isObject(result)) $throwTypeError("Async iterator result is not an object");
      isDone = !!result.done;
      value = isDone ? undefined : result.value;
    } catch (error) {
      this.#iterator = undefined;
      throw error;
    }
    if (this.#isCancelled) {
      this.#closeAndSettle();
      return false;
    }
    const writer = this.#writer;
    if (isDone || (value != null && writer === undefined)) {
      this.#end();
      return false;
    }
    if (value == null) return true;
    const written = callIfPresent(writer, "write", value);
    if (typeof written === "number" && written < 0) {
      const flushed = callIfPresent(writer, "flush", true);
      this.#goOnAfter($isPromise(flushed) ? flushed : resolvedWith(flushed));
      return false;
    }
    if (!$isPromise(written)) return true;
    markAsHandled(written);
    const status = $peekPromiseStatus(written);
    if (status === 2) throw $peekPromiseSettledValue(written);
    if (status === 1) return true;
    this.#goOnAfter(written);
    return false;
  }

  #goOnAfter(drained: Promise<unknown>): void {
    react(
      drained,
      () =>
        this.#guardUnlessDone(() => {
          if (this.#isCancelled) this.#closeAndSettle();
          else this.#run();
        }),
      error => this.#guardUnlessDone(() => this.#fail(error)),
    );
  }
}

const { pull, cancel, close } = IterableSource.prototype;

/** The iterator is made at once, so that an object can be used for more than one body. */
function createFromAsyncIterable(iterable: any): Readable {
  const isFunction = native.isAsyncGeneratorFunction(iterable);
  const method = isFunction ? iterable : iterable[Symbol.asyncIterator];
  const expected = "Expected an async generator";
  if (!$isCallable(method)) $throwTypeError(expected);
  const iterator = method.$call(isFunction ? undefined : iterable);
  if (!$isObject(iterator) || !$isCallable((iterator as any).next)) $throwTypeError(expected);
  const stream = new Readable();
  stream.lazySource = new DirectSource(new IterableSource(iterator), pull, cancel, close);
  return stream;
}

type Readable = InstanceType<typeof Readable>;

export default createFromAsyncIterable;
