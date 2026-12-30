/**
 * Streams over what Rust produces: the bytes of a Blob, of a file or a pipe, and of a body. The object of such a source
 * (ReadableStream.bind.ts) does nothing until somebody uses the stream.
 */
import type { NativeSourceOfStream, ReadableController, SourceAlgorithms } from "./readable";

/** What glue/streams_bun.c offers for the object of a native source. */
export interface NativeSourceBinding {
  /** `onClose` of the source reaches `adapter.handleClosed()`. The source keeps the adapter alive for that. */
  setCloseAdapter(handle: object, adapter: object | undefined): void;
  /** A paused file or pipe goes on reading. */
  readerAttached(handle: object): void;
  readerReleased(handle: object): void;
  /** How many bytes a Blob has left, -1 for another source. */
  blobRemaining(handle: object): number;
  /** Whether the source gets the bytes of a body as they come. */
  isByteStream(handle: object): boolean;
  setNextPullLimit(handle: object, limit: number): void;
  /** Of a view or a buffer. 0 for a detached one and for any other value. */
  byteLengthOf(value: unknown): number;
  /** The first `count` bytes. */
  copyOfBytes(view: Uint8Array, count: number): Uint8Array<ArrayBuffer>;
}

/** The members of BlobInternalReadableStreamSource and the two beside it that a stream calls. */
interface Handle {
  start(chunkSize: number): number | Uint8Array | undefined;
  /** Tells in `flags[0]` whether this was the last of it. */
  pull(view: Uint8Array, flags: boolean[]): unknown;
  drain(): Uint8Array | undefined;
  cancel(reason: unknown): void;
  updateRef(isEnabled: boolean): void;
}

const native = $cpp("glue/streams_bun.c", "createNativeSourceBinding") as NativeSourceBinding;
const {
  native: streams,
  resolvedWith,
  rejectedWith,
  reactToStart,
  isView,
  ViewFacts,
  defineMember,
  originalDecoding,
} = require("internal/webstreams/shared") as typeof import("./shared").default;
const { Readable, DefaultController, nothingToRead, isTaken, pullIfNeeded, controllerStarted, controllerFailed } =
  require("internal/webstreams/readable") as typeof import("./readable").default;

const { react, defer } = streams;
const { min, max, clz32 } = Math;
const unfinished = { stream: true };

type Readable = InstanceType<typeof Readable>;
type DefaultController = InstanceType<typeof DefaultController>;

/** What a byte stream pulls into until a chunk needs more: one TLS record. */
const firstSlabSize = 16 * 1024;
const minChunkSize = 64 * 1024;
const defaultChunkSize = 256 * 1024;
const maxChunkSize = 2 * 1024 * 1024;

const roundUpToPowerOfTwo = (size: number): number => 2 ** (32 - clz32(size - 1));

/** Gives the text of `bytes` to the stream. Without bytes: of what the decoder has kept. */
function enqueueText(controller: DefaultController | undefined, decoder: TextDecoder, bytes?: Uint8Array): void {
  const { decode } = originalDecoding();
  const text = bytes === undefined ? decode.$call(decoder) : decode.$call(decoder, bytes, unfinished);
  if (controller === undefined) return;
  if (text.length > 0) controller.enqueue(text);
  else if (bytes !== undefined) pullIfNeeded(controller, true);
}

function createController(stream: Readable, algorithms: SourceAlgorithms): DefaultController {
  const controller = new DefaultController(stream, algorithms, 1, undefined);
  reactToStart(undefined, controllerStarted, controllerFailed, controller);
  return controller;
}

function cancelHandle(handle: Handle, reason: unknown): Promise<unknown> {
  try {
    handle.updateRef(false);
    handle.cancel(reason);
    return resolvedWith(undefined);
  } catch (error) {
    return rejectedWith(error);
  }
}

class NativeSource implements NativeSourceOfStream {
  readonly handle: Handle;
  readonly isText: boolean;

  constructor(handle: Handle, isText: boolean) {
    this.handle = handle;
    this.isText = isText;
  }

  start(stream: Readable): void {
    if (stream.state !== "readable") return;
    const { handle, isText } = this;
    let started: number | Uint8Array | undefined;
    try {
      started = handle.start(defaultChunkSize);
    } catch (error) {
      stream.isDisturbed = true;
      throw error;
    }
    const isWhole = isView(started);
    const chunkSize = isWhole ? 0 : +(started as number);
    const buffered = isWhole ? (started as Uint8Array) : handle.drain();
    if (chunkSize !== 0) {
      const adapter = new NativeAdapter(handle, isText, max(chunkSize, defaultChunkSize));
      native.setCloseAdapter(handle, adapter);
      adapter.begin(createController(stream, adapter), buffered);
      return;
    }
    const controller = createController(stream, nothingToRead);
    if (native.byteLengthOf(buffered) > 0) {
      if (isText) {
        const { Decoder, decode } = originalDecoding();
        const text = decode.$call(new Decoder(), buffered);
        if (text.length > 0) controller.enqueue(text);
      } else {
        controller.enqueue(buffered);
      }
    }
    controller.close();
  }

  cancel(stream: Readable, reason: unknown): Promise<unknown> {
    return isTaken(stream) ? resolvedWith(undefined) : cancelHandle(this.handle, reason);
  }

  readerAttached(): void {
    native.readerAttached(this.handle);
  }

  /** Lets go of the event loop, unless the source has ended. */
  readerReleased(stream: Readable): void {
    const algorithms = stream.controller?.algorithms;
    if (!(algorithms instanceof NativeAdapter) || algorithms.isSevered) return;
    native.readerReleased(this.handle);
    this.handle.updateRef(false);
  }
}

const closeNow = (adapter: NativeAdapter) => adapter.closeNow();
const handleClosedNow = (adapter: NativeAdapter) => adapter.handleClosed();

/**
 * What the controller of a started stream pulls from. A source writes into a slab. A full slab goes to the reader as it
 * is, of any other the reader gets a copy, and the slab is used again.
 */
class NativeAdapter implements SourceAlgorithms {
  readonly #handle: Handle;
  readonly #decoder: TextDecoder | undefined;
  readonly #flags = [false];
  /** Nothing: no chunk is wanted any more. */
  #controller: DefaultController | undefined = undefined;
  #slab: Uint8Array | undefined = undefined;
  #chunkSize: number;
  #hasResized = false;
  #usesFirstSlab: boolean;
  #isClosed = false;
  /** The source is not called any more, and does not know this object. */
  isSevered = false;
  declare readonly linksAnotherStream: false;
  static {
    defineMember(this.prototype, "linksAnotherStream", false);
  }

  constructor(handle: Handle, isText: boolean, chunkSize: number) {
    this.#handle = handle;
    this.#decoder = isText ? new (originalDecoding().Decoder)() : undefined;
    this.#chunkSize = chunkSize;
    this.#usesFirstSlab = chunkSize > firstSlabSize && native.isByteStream(handle);
  }

  /** `buffered` is what the source had already when it was started. */
  begin(controller: DefaultController, buffered: Uint8Array | undefined): void {
    if (buffered === undefined) return;
    this.#controller = controller;
    if (this.#decoder === undefined) controller.enqueue(buffered);
    else enqueueText(controller, this.#decoder, buffered);
  }

  pull(controller: ReadableController): Promise<unknown> | undefined {
    try {
      return this.#pull(controller as DefaultController);
    } catch (error) {
      return rejectedWith(error);
    }
  }

  #pull(controller: DefaultController): Promise<unknown> | undefined {
    this.#controller ??= controller;
    if (this.isSevered || this.#isClosed) {
      this.#isClosed = true;
      defer(closeNow, this);
      this.#sever();
      return undefined;
    }
    const handle = this.#handle;
    const flags = this.#flags;
    flags[0] = false;
    if (this.#slab !== undefined) {
      const drained = handle.drain();
      if (drained) {
        this.#slab = this.#deliver(drained, this.#slab, flags[0], true);
        return undefined;
      }
    }
    const slab = this.#nextSlab();
    if (this.#usesFirstSlab) native.setNextPullLimit(handle, this.#chunkSize);
    const result = handle.pull(slab, flags);
    if ($isPromise(result)) {
      react(
        result,
        value => this.#pulled(value),
        error => this.#failed(error),
      );
      return result;
    }
    this.#keep(this.#deliver(result, slab, flags[0], false));
    return undefined;
  }

  #pulled(result: unknown): void {
    try {
      this.#keep(this.#deliver(result, this.#slab, this.#flags[0]!, false));
    } catch (error) {
      this.#controller?.error(error);
    }
  }

  #failed(error: unknown): void {
    this.#isClosed = true;
    const controller = this.#controller;
    this.#controller = undefined;
    controller?.error(error);
    this.#sever();
  }

  #keep(slab: Uint8Array | undefined): void {
    this.#slab = this.#isClosed ? undefined : slab;
  }

  cancel(reason: unknown): Promise<unknown> {
    this.#slab = undefined;
    this.#controller = undefined;
    if (this.isSevered) return resolvedWith(undefined);
    const cancelled = cancelHandle(this.#handle, reason);
    if ($peekPromiseStatus(cancelled) === 1) this.#sever();
    return cancelled;
  }

  /** The source ended by itself. */
  handleClosed(): void {
    this.#isClosed = true;
    if (this.#controller !== undefined) defer(closeNow, this);
    this.#sever();
  }

  closeNow(): void {
    const controller = this.#controller;
    this.#controller = undefined;
    this.#sever();
    if (controller === undefined || !controller.canCloseOrEnqueue) return;
    if (this.#decoder !== undefined) enqueueText(controller, this.#decoder);
    controller.close();
  }

  #sever(): void {
    this.#slab = undefined;
    if (this.isSevered) return;
    this.isSevered = true;
    native.setCloseAdapter(this.#handle, undefined);
  }

  /** A slab for the rest of a Blob is filled whole. One byte finds out that nothing is left. */
  #nextSlab(): Uint8Array {
    const remaining = native.blobRemaining(this.#handle);
    const size =
      remaining >= 0 ? min(this.#chunkSize, max(remaining, 1)) : this.#usesFirstSlab ? firstSlabSize : this.#chunkSize;
    if (this.#slab === undefined || native.byteLengthOf(this.#slab) !== size) {
      this.#slab = new Uint8Array($createUninitializedArrayBuffer(size));
    }
    return this.#slab;
  }

  /**
   * Doubles the size once when a pull fills the slab, as files do. When it does not, the next slab has the size of what
   * the source gives, so that from then on it is filled whole.
   */
  #adjustChunkSize(received: number, slabSize: number): void {
    const chunkSize = this.#chunkSize;
    if (received >= slabSize) {
      if (this.#hasResized) return;
      this.#hasResized = true;
      this.#chunkSize = min(chunkSize * 2, maxChunkSize);
    } else if (received > 0 && received < chunkSize) {
      this.#hasResized = true;
      this.#chunkSize = max(roundUpToPowerOfTwo(received), minChunkSize);
    }
  }

  /**
   * Gives what a pull returned to the reader. Returns the slab if it can be used again. `isDrained`: the bytes were
   * waiting in the source and do not tell how much a pull gets.
   */
  #deliver(result: unknown, slab: Uint8Array | undefined, isLast: boolean, isDrained: boolean): Uint8Array | undefined {
    let left = slab;
    if (typeof result === "number") {
      left = this.#deliverFromSlab(result, slab, isLast);
    } else if (typeof result === "boolean") {
      isLast = true;
    } else if (isView(result)) {
      if (this.#deliverChunk(result as Uint8Array, isLast, isDrained)) left = undefined;
    } else {
      throw $ERR_INVALID_STATE("Internal error: invalid result from pull. This is a bug in Bun. Please report it.");
    }
    if (!isLast) return left;
    defer(closeNow, this);
    return undefined;
  }

  #deliverFromSlab(received: number, slab: Uint8Array | undefined, isLast: boolean): Uint8Array | undefined {
    const isFirstSlab = this.#usesFirstSlab;
    const slabSize = slab === undefined ? 0 : native.byteLengthOf(slab);
    if (received >= firstSlabSize) this.#usesFirstSlab = false;
    if (!isLast)
      this.#adjustChunkSize(max(received, 0), slab !== undefined && !isFirstSlab ? slabSize : this.#chunkSize);
    if (slab === undefined || !(received > 0)) return slab;
    const count = min(received, slabSize);
    if (this.#decoder !== undefined) {
      enqueueText(this.#controller, this.#decoder, new Uint8Array(new ViewFacts(slab).buffer, 0, count));
      return slab;
    }
    if (count < slabSize || isFirstSlab) {
      this.#controller?.enqueue(native.copyOfBytes(slab, count));
      return slab;
    }
    this.#controller?.enqueue(slab);
    return undefined;
  }

  /** Returns whether the slab is too small from now on. */
  #deliverChunk(chunk: Uint8Array, isLast: boolean, isDrained: boolean): boolean {
    const outgrewFirstSlab = this.#usesFirstSlab && !isDrained;
    const byteLength = native.byteLengthOf(chunk);
    const isFull = byteLength >= this.#chunkSize;
    if (outgrewFirstSlab) this.#usesFirstSlab = false;
    if (!isLast && (isFull || outgrewFirstSlab)) {
      this.#adjustChunkSize(byteLength, isFull ? byteLength : this.#chunkSize);
    }
    if (byteLength > 0) {
      if (this.#decoder === undefined) this.#controller?.enqueue(chunk);
      else enqueueText(this.#controller, this.#decoder, chunk);
    }
    return outgrewFirstSlab && isFull && this.#decoder === undefined;
  }
}

function attachSource(stream: Readable, handle: object, isText: boolean): void {
  const source = new NativeSource(handle as Handle, isText);
  stream.native = source;
  stream.lazySource = source;
}

/** A stream of the bytes of `handle`, or of their text. */
function createNativeStream(handle: object, isText: boolean): Readable {
  const stream = new Readable();
  attachSource(stream, handle, isText);
  return stream;
}

/** `onClose` of a source. It can come out of a `pull()`, so the stream hears of it in a microtask. */
const sourceClosed = (adapter: object): void => defer(handleClosedNow, adapter);

export default { native, attachSource, createNativeStream, sourceClosed };
