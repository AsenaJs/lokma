/** The async iterator of a ReadableStream, and ReadableStream.from(). */
import type { ReadableController, ReadRequest, SourceAlgorithms } from "./readable";
import type { Brand } from "./shared";

const { native, resolvedWith, rejectedWith, isPending, chain, createBrand, defineMember } =
  require("internal/webstreams/shared") as typeof import("./shared").default;
const { createStream } = require("internal/webstreams/readable") as typeof import("./readable").default;

const { defer } = native;
const { create, getPrototypeOf } = Object;

type DefaultReader = InstanceType<typeof import("./readable").default.DefaultReader>;
type DefaultController = InstanceType<typeof import("./readable").default.DefaultController>;

const resolveLater = (promise: Promise<unknown>, value: unknown) => $resolvePromise(promise, value);
const rejectLater = (promise: Promise<unknown>, reason: unknown) => $rejectPromise(promise, reason);

/** The internal part of an async iterator. */
class StreamIterator {
  readonly #reader: DefaultReader;
  readonly #preventCancel: boolean;
  isFinished = false;
  /** The last promise that `next()` or `return()` gave out. The next call waits for it. */
  #ongoing: Promise<unknown> | undefined = undefined;

  constructor(reader: DefaultReader, preventCancel: boolean) {
    this.#reader = reader;
    this.#preventCancel = preventCancel;
  }

  next(): Promise<unknown> {
    const ongoing = this.#ongoing;
    if (ongoing === undefined || !isPending(ongoing)) return this.#next();
    const next = () => this.#next();
    return (this.#ongoing = chain(ongoing, next, next));
  }

  return(value: unknown): Promise<unknown> {
    const ongoing = this.#ongoing;
    if (ongoing === undefined || !isPending(ongoing)) return (this.#ongoing = this.#return(value));
    const end = () => this.#return(value);
    return (this.#ongoing = chain(ongoing, end, end));
  }

  #next(): Promise<unknown> {
    if (this.isFinished) return resolvedWith({ value: undefined, done: true });
    const reader = this.#reader;
    const result = $newPromise();
    if (this.#ongoing === undefined || !isPending(this.#ongoing)) this.#ongoing = result;
    try {
      if (reader.canTake()) defer(resolveLater, result, { value: reader.take(), done: false });
      else reader.read(new IteratorRequest(this, result));
    } catch (error) {
      if (this.#ongoing === result) this.#ongoing = undefined;
      throw error;
    }
    return result;
  }

  #return(value: unknown): Promise<unknown> {
    if (this.isFinished) return resolvedWith({ value, done: true });
    this.isFinished = true;
    const reader = this.#reader;
    const cancelled = this.#preventCancel ? resolvedWith(undefined) : reader.cancel(value);
    reader.release();
    return chain(cancelled, () => ({ value, done: true }));
  }

  finish(): void {
    this.isFinished = true;
    this.#reader.release();
  }
}

/** The read request of `next()`. Its promise settles in a microtask. */
class IteratorRequest implements ReadRequest {
  next: ReadRequest | undefined = undefined;
  readonly #iterator: StreamIterator;
  readonly #promise: Promise<unknown>;

  constructor(iterator: StreamIterator, promise: Promise<unknown>) {
    this.#iterator = iterator;
    this.#promise = promise;
  }

  chunk(value: unknown): void {
    defer(resolveLater, this.#promise, { value, done: false });
  }

  close(): void {
    this.#iterator.finish();
    defer(resolveLater, this.#promise, { value: undefined, done: true });
  }

  error(reason: unknown): void {
    this.#iterator.finish();
    defer(rejectLater, this.#promise, reason);
  }
}

const iteratorBrand: Brand<StreamIterator> = createBrand();

function wrongIterator(method: string): Error {
  const error = $ERR_INVALID_THIS("ReadableStreamAsyncIterator");
  error.message = `Can only call ReadableStreamAsyncIterator.${method} on instances of ReadableStreamAsyncIterator`;
  return error;
}

const iteratorMethods = {
  next(): Promise<unknown> {
    const iterator = iteratorBrand.of(this);
    if (iterator === undefined) return rejectedWith(wrongIterator("next"));
    try {
      return iterator.next();
    } catch (error) {
      return rejectedWith(error);
    }
  },
  return(value: unknown): Promise<unknown> {
    const iterator = iteratorBrand.of(this);
    if (iterator === undefined) return rejectedWith(wrongIterator("return"));
    return iterator.return(value);
  },
};

/** %AsyncIteratorPrototype% */
const asyncIteratorPrototype = getPrototypeOf(getPrototypeOf(async function* () {}.prototype));
const iteratorPrototype = create(asyncIteratorPrototype);
defineMember(iteratorPrototype, "next", iteratorMethods.next);
defineMember(iteratorPrototype, "return", iteratorMethods.return);

function createAsyncIterator(reader: DefaultReader, preventCancel: boolean): object {
  const facade = create(iteratorPrototype) as object;
  iteratorBrand.attach(facade, new StreamIterator(reader, preventCancel));
  return facade;
}

export interface IteratorLike {
  next(): unknown;
  /** Nothing: the iterator has no `return`. */
  return(reason: unknown): unknown;
}

/** An iterator record of an async iterator. */
class AsyncIteratorRecord implements IteratorLike {
  readonly #iterator: any;
  readonly #next: any;

  constructor(iterator: any) {
    this.#iterator = iterator;
    this.#next = iterator.next;
  }

  next(): unknown {
    return callMethod(this.#next, this.#iterator);
  }

  return(reason: unknown): unknown {
    const method = this.#iterator.return;
    if (method == null) return undefined;
    if (!$isCallable(method)) $throwTypeError("The async iterator's return property must be callable");
    return resolvedWith(method.$call(this.#iterator, reason));
  }
}

function callMethod(method: any, self: unknown): unknown {
  if (!$isCallable(method)) $throwTypeError("The iterator's next property must be callable");
  return method.$call(self);
}

/** CreateAsyncFromSyncIterator: an iterator that gives the values of a sync one once they are resolved. */
class SyncIteratorRecord implements IteratorLike {
  readonly #iterator: any;
  readonly #next: any;

  constructor(iterator: any) {
    this.#iterator = iterator;
    this.#next = iterator.next;
  }

  next(): unknown {
    return this.#continue(callMethod(this.#next, this.#iterator), true);
  }

  return(reason: unknown): unknown {
    const method = this.#iterator.return;
    if (method == null) return undefined;
    if (!$isCallable(method)) $throwTypeError("The iterator's return property must be callable");
    return this.#continue(method.$call(this.#iterator, reason), false);
  }

  /** AsyncFromSyncIteratorContinuation */
  #continue(result: any, closesOnRejection: boolean): Promise<unknown> {
    if (!$isObject(result)) $throwTypeError("Iterator result is not an object");
    const done = !!(result as any).done;
    const { value } = result as any;
    const closes = closesOnRejection && !done;
    return chain(
      resolvedWith(value),
      value => ({ value, done }),
      closes
        ? reason => {
            this.#close();
            throw reason;
          }
        : undefined,
    );
  }

  /** IteratorClose for an iteration that failed: an error of `return` is less than the one that led here. */
  #close(): void {
    try {
      this.#iterator.return?.();
    } catch {}
  }
}

function throwNotIterable(value: unknown): never {
  throw $ERR_ARG_NOT_ITERABLE(`${native.inspectValue(value)} must be iterable`);
}

/** GetMethod, for a value of any type. */
function methodOf(value: any, name: symbol): Function | undefined {
  const method = value[name];
  if (method == null) return undefined;
  if (!$isCallable(method)) throwNotIterable(value);
  return method;
}

/** GetIterator(iterable, async) */
function toIterator(iterable: unknown): IteratorLike {
  const asyncMethod = methodOf(iterable, Symbol.asyncIterator);
  const method = asyncMethod ?? methodOf(iterable, Symbol.iterator) ?? throwNotIterable(iterable);
  const iterator = method.$call(iterable);
  if (!$isObject(iterator)) throw $ERR_INVALID_STATE_TypeError("The iterator method must return an object");
  return asyncMethod === undefined ? new SyncIteratorRecord(iterator) : new AsyncIteratorRecord(iterator);
}

/** The source of a stream that `ReadableStream.from()` made. */
class IteratorSource implements SourceAlgorithms {
  readonly #iterator: IteratorLike;
  declare readonly linksAnotherStream: false;
  static {
    defineMember(this.prototype, "linksAnotherStream", false);
  }

  constructor(iterator: IteratorLike) {
    this.#iterator = iterator;
  }

  pull(controller: ReadableController): Promise<unknown> {
    try {
      return chain(resolvedWith(this.#iterator.next()), result => {
        if (!$isObject(result)) {
          $throwTypeError("The promise returned by the async iterator's next() method must fulfill with an object");
        }
        if ((result as any).done) (controller as DefaultController).close();
        else (controller as DefaultController).enqueue((result as any).value);
      });
    } catch (error) {
      return rejectedWith(error);
    }
  }

  cancel(reason: unknown): Promise<unknown> {
    try {
      const returned = this.#iterator.return(reason);
      if (returned === undefined) return resolvedWith(undefined);
      return chain(returned as Promise<unknown>, result => {
        if (!$isObject(result)) {
          $throwTypeError("The promise returned by the async iterator's return() method must fulfill with an object");
        }
      });
    } catch (error) {
      return rejectedWith(error);
    }
  }
}

/** ReadableStreamFromIterable */
const createFromIterable = (iterable: unknown) => createStream(new IteratorSource(toIterator(iterable)), undefined, 0);

export default { createAsyncIterator, createFromIterable };
