/**
 * What all parts of the web streams use: promises, buffers, queues, the conversion of dictionaries and the definition of
 * a class as Web IDL describes it.
 *
 * A public object carries one private field, its internal part. The algorithms of the Streams standard work on the
 * internal parts alone, so nothing that a program does to an object or a prototype reaches them. What the standard
 * describes as algorithms that a controller stores is an object with methods here (`SourceAlgorithms`,
 * `SinkAlgorithms`, `TransformAlgorithms`): no stream makes closures of its own.
 */
import type { InspectOptions } from "node:util";

export interface WebStreamsBinding {
  /**
   * PerformPromiseThen without a promise for the result: neither `then` nor `constructor` of the promise is read. An
   * error that a handler throws is reported as uncaught.
   */
  react(promise: Promise<unknown>, onFulfilled: (value: any) => void, onRejected: (reason: any) => void): void;
  /** Calls `job(first, second)` in a microtask of its own. */
  defer(job: (first: any, second: any) => void, first?: unknown, second?: unknown): void;
  /** Whether the value is a promise whose reactions no program can see: no subclass, and nobody replaced `then`. */
  isPlainPromise(value: unknown): value is Promise<unknown>;
  /** Whether too little of the stack is left to pull or cancel another stream from here. */
  isStackLow(): boolean;
  createAbortController(): AbortController;
  /** Also with `undefined`, which makes an AbortError. */
  abort(controller: AbortController, reason: unknown): void;
  signalOf(controller: AbortController): AbortSignal;
  isAbortSignal(value: unknown): value is AbortSignal;
  isAborted(signal: AbortSignal): boolean;
  abortReason(signal: AbortSignal): unknown;
  /** The value as it stands in the message of an error: a function by its name, an object in one line. */
  inspectValue(value: unknown): string;
  /** Gives an error without a stack position the frames of the functions that await `promise`. */
  attachAsyncStack(error: unknown, promise: Promise<unknown>): void;
  /** `Function.prototype.bind`, whatever the program has made of it. */
  bind: Function["bind"];
  /** A constructor that calls `body` with `new.target` as `this`, and gives what it returns. */
  constructorOf<Body extends Function>(body: Body): any;
  /** The algorithm runs before the listeners of the program. Returns what `removeAbortAlgorithm` takes. */
  addAbortAlgorithm(signal: AbortSignal, algorithm: (reason: unknown) => void): number;
  removeAbortAlgorithm(signal: AbortSignal, id: number): void;
}

const native = $cpp("glue/streams.c", "createWebStreamsBinding") as WebStreamsBinding;
const { react, defer, isPlainPromise } = native;

const { constructorOf } = native;
const { create, getOwnPropertyDescriptor, getPrototypeOf, defineProperty } = Object;
const noop = () => {};

function resolvedWith(value: unknown): Promise<any> {
  const promise = $newPromise();
  $resolvePromise(promise, value);
  return promise;
}

function rejectedWith(reason: unknown): Promise<any> {
  const promise = $newPromise();
  $rejectPromise(promise, reason);
  return promise;
}

function markAsHandled<T>(promise: Promise<T>): Promise<T> {
  $pokePromiseAsHandled(promise);
  return promise;
}

/** Rejects a promise that nobody has to observe. */
function rejectAsHandled(promise: Promise<unknown>, reason: unknown): void {
  $pokePromiseAsHandled(promise);
  $rejectPromise(promise, reason);
}

function rejectedWithAsHandled(reason: unknown): Promise<any> {
  const promise = $newPromise();
  rejectAsHandled(promise, reason);
  return promise;
}

const isPending = (promise: Promise<unknown>): boolean => $peekPromiseStatus(promise) === 0;

/** The promise that `promise.then(onFulfilled, onRejected)` would give. */
function chain(
  promise: Promise<unknown>,
  onFulfilled: (value: any) => unknown,
  onRejected?: (reason: any) => unknown,
): Promise<any> {
  const result = $newPromise();
  const settledBy = (handler: (value: any) => unknown) => (value: any) => {
    try {
      $resolvePromise(result, handler(value));
    } catch (error) {
      $rejectPromise(result, error);
    }
  };
  react(
    promise,
    settledBy(onFulfilled),
    onRejected === undefined ? reason => $rejectPromise(result, reason) : settledBy(onRejected),
  );
  return result;
}

/** What a method of the program returned, as a promise. Nothing, if there is nothing to wait for. */
function pendingResult(value: unknown): Promise<unknown> | undefined {
  if (!$isObject(value)) return undefined;
  return isPlainPromise(value) ? value : resolvedWith(value);
}

/** Reacts to an algorithm. One that has ended already still takes a microtask, but no promise. */
function reactToAlgorithm<T>(
  promise: Promise<unknown> | undefined,
  onFulfilled: (context: T) => void,
  onRejected: (context: T, reason: unknown) => void,
  context: T,
): void {
  if (promise === undefined || $peekPromiseStatus(promise) === 1) defer(onFulfilled, context);
  else
    react(
      promise,
      () => onFulfilled(context),
      reason => onRejected(context, reason),
    );
}

/** The same for what a start algorithm returned: the first microtask after it, and any thenable is waited for. */
function reactToStart<T>(
  startResult: unknown,
  onFulfilled: (context: T) => void,
  onRejected: (context: T, reason: unknown) => void,
  context: T,
): void {
  reactToAlgorithm($isObject(startResult) ? resolvedWith(startResult) : undefined, onFulfilled, onRejected, context);
}

/** An entry of a Queue: the queue is a chain through its entries. */
export interface Linked {
  next: any;
}

/**
 * An empty queue has no property of its own, so what extends it pays for the queue only once something is in it.
 */
class Queue<T extends Linked> {
  declare first: T | undefined;
  declare last: T | undefined;
  declare length: number;
  static {
    defineMember(this.prototype, "first", undefined);
    defineMember(this.prototype, "last", undefined);
    defineMember(this.prototype, "length", 0);
  }

  push(entry: T): void {
    if (this.first === undefined) this.first = entry;
    else this.last!.next = entry;
    this.last = entry;
    this.length++;
  }

  shift(): T {
    const entry = this.first!;
    this.first = entry.next;
    entry.next = undefined;
    if (--this.length === 0) this.last = undefined;
    return entry;
  }

  clear(): void {
    this.first = undefined;
    this.last = undefined;
    this.length = 0;
  }

  /** Empties the queue and returns what was in it. */
  takeAll(): Queue<T> {
    const taken = new Queue<T>();
    taken.first = this.first;
    taken.last = this.last;
    taken.length = this.length;
    this.clear();
    return taken;
  }

  removeAllButFirst(): void {
    const { first } = this;
    if (first === undefined) return;
    first.next = undefined;
    this.last = first;
    this.length = 1;
  }
}

/** An entry of a queue-with-sizes. */
class ValueWithSize implements Linked {
  next: ValueWithSize | undefined = undefined;
  constructor(
    readonly value: unknown,
    readonly size: number,
  ) {}
}

export interface QueueWithSizes extends Queue<ValueWithSize> {
  queueTotalSize: number;
}

/** EnqueueValueWithSize */
function enqueueValueWithSize(container: QueueWithSizes, value: unknown, size: number): void {
  if (!(size >= 0) || size === Infinity) {
    $throwRangeError("The queuing strategy's chunk size must be a non-negative, finite number");
  }
  container.push(new ValueWithSize(value, size));
  container.queueTotalSize += size;
}

/** DequeueValue */
function dequeueValue(container: QueueWithSizes): unknown {
  const { value, size } = container.shift();
  container.queueTotalSize -= size;
  if (container.queueTotalSize < 0) container.queueTotalSize = 0;
  return value;
}

/** ResetQueue */
function resetQueue(container: Queue<any> & { queueTotalSize: number }): void {
  container.clear();
  container.queueTotalSize = 0;
}

const getterOf = (prototype: object, name: PropertyKey): (() => any) => getOwnPropertyDescriptor(prototype, name)!.get!;

const bufferPrototype = ArrayBuffer.prototype;
const getBufferByteLength = getterOf(bufferPrototype, "byteLength");
const getBufferDetached = getterOf(bufferPrototype, "detached");
const { slice, transferToFixedLength } = bufferPrototype;
const { isView } = ArrayBuffer;
const typedArrayPrototype = getPrototypeOf(Uint8Array.prototype);
const { set } = typedArrayPrototype;
const getTypedArrayName = getterOf(typedArrayPrototype, Symbol.toStringTag);
const typedArrayGetters = {
  buffer: getterOf(typedArrayPrototype, "buffer"),
  byteLength: getterOf(typedArrayPrototype, "byteLength"),
  byteOffset: getterOf(typedArrayPrototype, "byteOffset"),
};
const DataViewConstructor = DataView;
const dataViewPrototype = DataView.prototype;
const dataViewGetters = {
  buffer: getterOf(dataViewPrototype, "buffer"),
  byteLength: getterOf(dataViewPrototype, "byteLength"),
  byteOffset: getterOf(dataViewPrototype, "byteOffset"),
};

export type ViewConstructor = new (buffer: ArrayBuffer, byteOffset: number, length: number) => ArrayBufferView;

interface ViewKind {
  readonly constructor: ViewConstructor;
  /** 1 for a DataView. */
  readonly elementSize: number;
}

const kindOf = (constructor: any): ViewKind => ({ constructor, elementSize: constructor.BYTES_PER_ELEMENT });

const viewKinds: Record<string, ViewKind> = {
  __proto__: null as any,
  Int8Array: kindOf(Int8Array),
  Uint8Array: kindOf(Uint8Array),
  Uint8ClampedArray: kindOf(Uint8ClampedArray),
  Int16Array: kindOf(Int16Array),
  Uint16Array: kindOf(Uint16Array),
  Int32Array: kindOf(Int32Array),
  Uint32Array: kindOf(Uint32Array),
  Float16Array: kindOf(Float16Array),
  Float32Array: kindOf(Float32Array),
  Float64Array: kindOf(Float64Array),
  BigInt64Array: kindOf(BigInt64Array),
  BigUint64Array: kindOf(BigUint64Array),
};
const dataViewKind: ViewKind = { constructor: DataViewConstructor as any, elementSize: 1 };

/** What the internal slots of a view hold. */
class ViewFacts {
  readonly buffer: ArrayBuffer;
  readonly byteOffset: number;
  readonly byteLength: number;
  readonly kind: ViewKind;

  /** `view` has to pass `isView`. A DataView whose buffer is detached throws when it is asked, a typed array gives 0. */
  constructor(view: ArrayBufferView) {
    const name = getTypedArrayName.$call(view);
    const getters = name === undefined ? dataViewGetters : typedArrayGetters;
    this.kind = name === undefined ? dataViewKind : viewKinds[name]!;
    this.buffer = getters.buffer.$call(view);
    const isGone = name === undefined && !isSharedBuffer(this.buffer) && isDetachedBuffer(this.buffer);
    this.byteOffset = isGone ? 0 : getters.byteOffset.$call(view);
    this.byteLength = isGone ? 0 : getters.byteLength.$call(view);
  }
}

function isArrayBuffer(value: unknown): value is ArrayBuffer {
  try {
    getBufferByteLength.$call(value);
    return true;
  } catch {
    return false;
  }
}

/** For the buffer of a view, which is an ArrayBuffer or a SharedArrayBuffer. */
const isSharedBuffer = (buffer: ArrayBufferLike): boolean => !isArrayBuffer(buffer);

const isDetachedBuffer = (buffer: ArrayBuffer): boolean => getBufferDetached.$call(buffer);

const byteLengthOfBuffer = (buffer: ArrayBuffer): number => getBufferByteLength.$call(buffer);

/** TransferArrayBuffer. The new buffer has a fixed length whatever the old one had. */
function transferBuffer(buffer: ArrayBuffer): ArrayBuffer {
  if (isSharedBuffer(buffer)) $throwTypeError("Cannot transfer an ArrayBuffer that is not detachable");
  return transferToFixedLength.$call(buffer);
}

/** CloneArrayBuffer */
function cloneBuffer(buffer: ArrayBuffer, byteOffset: number, byteLength: number): ArrayBuffer {
  const clone = new ArrayBuffer(byteLength);
  copyBytes(clone, 0, buffer, byteOffset, byteLength);
  return clone;
}

/** CloneAsUint8Array */
function cloneAsUint8Array(view: ArrayBufferView): Uint8Array<ArrayBuffer> {
  const { buffer, byteOffset, byteLength } = new ViewFacts(view);
  return new Uint8Array(cloneBuffer(buffer, byteOffset, byteLength));
}

/** CopyDataBlockBytes */
function copyBytes(to: ArrayBuffer, toIndex: number, from: ArrayBuffer, fromIndex: number, count: number): void {
  set.$call(new Uint8Array(to, toIndex, count), new Uint8Array(from, fromIndex, count));
}

/** Converts to an `unsigned long long` with [EnforceRange]. */
function toUnsignedLongLong(value: any): number {
  const number = +value;
  const integer = number < 0 ? -Math.floor(-number) : Math.floor(number);
  if (!(integer >= 0 && integer <= 9007199254740991)) {
    $throwTypeError(`Value ${number} is outside the range [0, 9007199254740991]`);
  }
  return integer;
}

/** A member of a dictionary that is a callback function. */
function callbackMember(dictionary: any, name: string, owner: string): Function | undefined {
  const value = dictionary[name];
  if (value !== undefined && !$isCallable(value))
    $throwTypeError(`The ${owner}'s '${name}' property must be a function`);
  return value;
}

/** Calls `start` of what a program gave to a constructor, if it has one. */
function callStart(
  given: { readonly object: unknown; readonly start: Function | undefined } | undefined,
  controller: { readonly facade: object },
): unknown {
  if (given === undefined || given.start === undefined) return undefined;
  return given.start.$call(given.object, controller.facade);
}

export interface Strategy {
  readonly highWaterMark: number | undefined;
  readonly size: ((chunk: unknown) => unknown) | undefined;
}

const noStrategy: Strategy = { highWaterMark: undefined, size: undefined };

/** Converts a QueuingStrategy. `message` is for a value that is no object. */
function toStrategy(value: any, message: string): Strategy {
  if (value == null) return noStrategy;
  if (!$isObject(value)) $throwTypeError(message);
  const highWaterMark = (value as any).highWaterMark;
  return {
    highWaterMark: highWaterMark === undefined ? undefined : +highWaterMark,
    size: callbackMember(value, "size", "queuing strategy") as any,
  };
}

/** ExtractHighWaterMark */
function highWaterMarkOf({ highWaterMark }: Strategy, fallback: number): number {
  if (highWaterMark === undefined) return fallback;
  if (!(highWaterMark >= 0)) {
    $throwRangeError("The queuing strategy's highWaterMark must be a non-negative, non-NaN number");
  }
  return highWaterMark;
}

const stampObject: new (object: object) => object = function (object: object) {
  return object;
} as any;

export interface Brand<Internal extends object> {
  /** Makes `object` the public face of `internal`. */
  attach(object: object, internal: Internal): void;
  /** The internal part of a public object. Nothing for any other value, also for one that inherits from such an object. */
  of(value: unknown): Internal | undefined;
  /** Gives a public object another internal part. */
  replace(object: object, internal: Internal): void;
}

function createBrand<Internal extends object>(): Brand<Internal> {
  class Branded extends stampObject {
    #internal: Internal;
    constructor(object: object, internal: Internal) {
      super(object);
      this.#internal = internal;
    }
    static of(value: unknown): Internal | undefined {
      return $isObject(value) && #internal in (value as object) ? (value as unknown as Branded).#internal : undefined;
    }
    static replace(object: object, internal: Internal): void {
      (object as Branded).#internal = internal;
    }
  }
  return {
    attach: (object, internal) => void new Branded(object, internal),
    of: Branded.of,
    replace: Branded.replace,
  };
}

/** A member as an assignment would make it, without asking the prototypes for a setter. */
function defineMember(object: object, name: PropertyKey, value: unknown): void {
  defineProperty(object, name, { __proto__: null, value, writable: true, enumerable: true, configurable: true });
}

const inspectCustom = Symbol.for("nodejs.util.inspect.custom");

/** `ReadableStream { locked: false }`, for util.inspect. */
function inspectAs(name: string, facts: object, options: InspectOptions | undefined): string {
  const { inspect } = require("internal/util/inspect");
  const depth = $isObject(options) ? (options as InspectOptions).depth : undefined;
  return `${name} ${inspect(facts, { ...options, depth: depth == null ? null : +depth - 1 })}`;
}

/** Defines `[Symbol.toStringTag]` and what util.inspect shows, after the other members. */
function defineTagAndInspection(prototype: object, name: string, factsOf: (value: unknown) => object | undefined) {
  const inspection = {
    anonymous(this: unknown, depth: any, options: InspectOptions) {
      const facts = factsOf(this);
      return facts === undefined || +depth < 0 ? this : inspectAs(name, facts, options);
    },
  }.anonymous;
  defineProperty(prototype, inspectCustom, { __proto__: null, value: inspection, writable: true, configurable: true });
  defineProperty(prototype, Symbol.toStringTag, { __proto__: null, value: name, configurable: true });
}

/**
 * Gives `constructor` the prototype that Web IDL describes. `prototype` is an object literal whose first member is
 * `constructor`: its methods and accessors are enumerable, as those of an interface are.
 */
function defineInterface(
  constructor: Function,
  prototype: { constructor: Function },
  factsOf: (value: unknown) => object | undefined,
): void {
  defineProperty(prototype, "constructor", { __proto__: null, enumerable: false });
  defineTagAndInspection(prototype, constructor.name, factsOf);
  defineProperty(constructor, "prototype", {
    __proto__: null,
    value: prototype,
    writable: false,
    enumerable: false,
    configurable: false,
  });
}

/** ERR_INVALID_ARG_TYPE for an argument of a class. Its text is that of native code, not that of node. */
function wrongType(name: string, type: string, value: unknown): Error {
  const error = $ERR_INVALID_ARG_TYPE(name, type, value);
  const { message } = error;
  const start = `The "${name}" argument must be `;
  const words = "an instance of";
  if (message.slice(start.length, start.length + words.length) === words) {
    error.message = `${start}of type${message.slice(start.length + words.length)}`;
  }
  return error;
}

interface Decoding {
  readonly Decoder: typeof TextDecoder;
  readonly decode: TextDecoder["decode"];
  readonly getEncoding: (this: TextDecoder) => string;
}

let decoding: Decoding | undefined;

/** TextDecoder as its class is made, whatever the program has made of the global or of the prototype. */
function originalDecoding(): Decoding {
  if (decoding !== undefined) return decoding;
  const Decoder = $cpp("glue/bindgen.c", "getTextDecoderConstructor") as typeof TextDecoder;
  const member = $newCppFunction("glue/bindgen.c", "jsBindgenClassMember", 2) as (
    instance: object,
    name: string,
  ) => any;
  const instance = new Decoder();
  return (decoding = { Decoder, decode: member(instance, "decode"), getEncoding: member(instance, "encoding") });
}

/** OrdinaryCreateFromConstructor, for a constructor that converts its arguments first. */
function createFrom(newTarget: Function | undefined, fallback: object): object {
  const { prototype } = newTarget!;
  return create($isObject(prototype) ? prototype : fallback);
}

/** For an interface that a program can construct, called without `new`. */
function throwCalledWithoutNew(name: string): never {
  const error = $ERR_ILLEGAL_CONSTRUCTOR();
  error.message = `Use \`new ${name}(...)\` instead of \`${name}(...)\``;
  throw error;
}

function throwIllegalConstructor(): never {
  throw $ERR_ILLEGAL_CONSTRUCTOR();
}

export default {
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
  ValueWithSize,
  enqueueValueWithSize,
  dequeueValue,
  resetQueue,
  isView,
  ViewFacts,
  isArrayBuffer,
  isSharedBuffer,
  isDetachedBuffer,
  byteLengthOfBuffer,
  transferBuffer,
  cloneBuffer,
  cloneAsUint8Array,
  copyBytes,
  uint8Kind: viewKinds.Uint8Array!,
  toUnsignedLongLong,
  callbackMember,
  callStart,
  toStrategy,
  highWaterMarkOf,
  createBrand,
  defineMember,
  defineInterface,
  constructorOf,
  createFrom,
  originalDecoding,
  wrongType,
  throwCalledWithoutNew,
  throwIllegalConstructor,
};
