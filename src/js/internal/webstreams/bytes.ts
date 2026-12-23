/** The controller of a readable byte stream, its BYOB request and the BYOB reader. */
import type { PullingController, ReadRequest, SourceAlgorithms } from "./readable";
import type { Brand, Linked } from "./shared";

const {
  rejectedWith,
  reactToStart,
  Queue,
  resetQueue,
  isView,
  ViewFacts,
  isSharedBuffer,
  isDetachedBuffer,
  byteLengthOfBuffer,
  transferBuffer,
  cloneBuffer,
  copyBytes,
  uint8Kind,
  toUnsignedLongLong,
  createBrand,
  defineMember,
  defineInterface,
  throwCalledWithoutNew,
  throwIllegalConstructor,
  constructorOf,
  createFrom,
} = require("internal/webstreams/shared") as typeof import("./shared").default;
const {
  Readable,
  Reader,
  PromiseRequest,
  nothingToRead,
  readableBrand,
  isLocked,
  readRequestCount,
  readIntoRequestCount,
  fulfillRequest,
  forgetSource,
  closeStream,
  failStream,
  afterDrain,
  pullIfNeeded,
  controllerStarted,
  controllerFailed,
  notAttached,
} = require("internal/webstreams/readable") as typeof import("./readable").default;

type Readable = InstanceType<typeof Readable>;
type Facts = InstanceType<typeof ViewFacts>;
type Queue<T extends Linked> = InstanceType<typeof Queue<T>>;

const { create, getOwnPropertyDescriptor } = Object;
const byteLengthOfSharedBuffer = getOwnPropertyDescriptor(SharedArrayBuffer.prototype, "byteLength")!.get!;

/** An entry of the queue: a part of a buffer that belongs to the stream alone. */
class ByteChunk implements Linked {
  next: ByteChunk | undefined = undefined;
  constructor(
    readonly buffer: ArrayBuffer,
    public byteOffset: number,
    public byteLength: number,
  ) {}
}

/** A pull-into descriptor: a view that waits to be filled. */
class PullInto implements Linked {
  next: PullInto | undefined = undefined;
  buffer: ArrayBuffer;
  readonly bufferByteLength: number;
  readonly byteOffset: number;
  readonly byteLength: number;
  bytesFilled = 0;
  readonly minimumFill: number;
  readonly kind: Facts["kind"];
  /** `none`: the reader has released its lock. */
  reader: "default" | "byob" | "none";

  constructor(
    buffer: ArrayBuffer,
    byteOffset: number,
    byteLength: number,
    minimumFill: number,
    kind: Facts["kind"],
    reader: "default" | "byob",
  ) {
    this.buffer = buffer;
    this.bufferByteLength = byteLengthOfBuffer(buffer);
    this.byteOffset = byteOffset;
    this.byteLength = byteLength;
    this.minimumFill = minimumFill;
    this.kind = kind;
    this.reader = reader;
  }
}

/** The internal part of a ReadableStreamBYOBRequest. */
class BYOBRequest {
  constructor(
    public controller: ByteController | undefined,
    public view: Uint8Array | undefined,
  ) {}
}

/** The internal part of a ReadableStreamBYOBReader. */
class BYOBReader extends Reader {
  declare readonly isBYOB: true;
  static {
    defineMember(this.prototype, "isBYOB", true);
  }

  /** SetUpReadableStreamBYOBReader */
  constructor(stream: Readable) {
    if (!isLocked(stream) && !stream.controller?.isByteController) {
      $throwTypeError("A BYOB reader requires a ReadableStream with an underlying byte source");
    }
    super(stream);
  }

  /** ReadableStreamBYOBReaderRead */
  read(facts: Facts, min: number, request: ReadRequest): void {
    const stream = this.stream!;
    stream.isDisturbed = true;
    if (stream.state === "errored") request.error(stream.storedError);
    else (stream.controller as ByteController).pullInto(facts, min, request);
  }
}

const byteControllerBrand: Brand<ByteController> = createBrand();
const byobRequestBrand: Brand<BYOBRequest> = createBrand();
const byobReaderBrand: Brand<BYOBReader> = createBrand();

/** The internal part of a ReadableByteStreamController. */
class ByteController implements PullingController {
  readonly stream: Readable;
  algorithms: SourceAlgorithms;
  readonly highWaterMark: number;
  readonly autoAllocateChunkSize: number | undefined;
  readonly queue = new Queue<ByteChunk>();
  queueTotalSize = 0;
  readonly pendingPullIntos = new Queue<PullInto>();
  isStarted = false;
  isCloseRequested = false;
  isPulling = false;
  pullsAgain = false;
  declare readonly isByteController: true;
  declare readonly refusesReads: false;
  #byobRequest: BYOBRequest | undefined = undefined;
  #byobRequestFacade: object | undefined = undefined;
  #facade: object | undefined;

  static {
    defineMember(this.prototype, "isByteController", true);
    defineMember(this.prototype, "refusesReads", false);
  }

  constructor(
    stream: Readable,
    algorithms: SourceAlgorithms,
    highWaterMark: number,
    autoAllocateChunkSize: number | undefined,
  ) {
    this.stream = stream;
    this.algorithms = algorithms;
    this.highWaterMark = highWaterMark;
    this.autoAllocateChunkSize = autoAllocateChunkSize;
    stream.controller = this;
  }

  get facade(): object {
    let facade = this.#facade;
    if (facade === undefined) {
      facade = this.#facade = create(byteControllerPrototype) as object;
      byteControllerBrand.attach(facade, this);
    }
    return facade;
  }

  get queueLength(): number {
    return this.queue.length;
  }

  /** ReadableByteStreamControllerGetDesiredSize */
  get desiredSize(): number | null {
    const { state } = this.stream;
    if (state === "errored") return null;
    return state === "closed" ? 0 : this.highWaterMark - this.queueTotalSize;
  }

  /** ReadableByteStreamControllerShouldCallPull */
  get shouldPull(): boolean {
    const { stream } = this;
    if (stream.state !== "readable" || this.isCloseRequested || !this.isStarted) return false;
    return readRequestCount(stream) > 0 || readIntoRequestCount(stream) > 0 || this.desiredSize! > 0;
  }

  /** ReadableByteStreamControllerGetBYOBRequest */
  get byobRequest(): BYOBRequest | undefined {
    const { first } = this.pendingPullIntos;
    if (this.#byobRequest === undefined && first !== undefined) {
      const { buffer, byteOffset, bytesFilled, byteLength } = first;
      const view = new Uint8Array(buffer, byteOffset + bytesFilled, byteLength - bytesFilled);
      this.#byobRequest = new BYOBRequest(this, view);
    }
    return this.#byobRequest;
  }

  get byobRequestFacade(): object | null {
    const request = this.byobRequest;
    if (request === undefined) return null;
    if (this.#byobRequestFacade === undefined) {
      this.#byobRequestFacade = create(byobRequestPrototype) as object;
      byobRequestBrand.attach(this.#byobRequestFacade, request);
    }
    return this.#byobRequestFacade;
  }

  /** ReadableByteStreamControllerInvalidateBYOBRequest */
  #invalidateRequest(): void {
    const request = this.#byobRequest;
    if (request === undefined) return;
    request.controller = undefined;
    request.view = undefined;
    this.#byobRequest = undefined;
    this.#byobRequestFacade = undefined;
  }

  pullSteps(request: ReadRequest): void {
    if (this.queueTotalSize > 0) {
      this.#fulfillFromQueue(request);
      return;
    }
    const { autoAllocateChunkSize: size } = this;
    let pullInto: PullInto | undefined;
    if (size !== undefined) {
      try {
        pullInto = new PullInto(new ArrayBuffer(size), 0, size, 1, uint8Kind, "default");
      } catch (error) {
        request.error(error);
        return;
      }
    }
    this.stream.reader!.requests.push(request);
    if (pullInto !== undefined) this.pendingPullIntos.push(pullInto);
    pullIfNeeded(this, true);
  }

  cancelSteps(reason: unknown): Promise<unknown> {
    this.#clearPullIntos();
    resetQueue(this);
    const cancelled = this.algorithms.cancel(reason);
    this.clearAlgorithms();
    return cancelled;
  }

  releaseSteps(): void {
    const { first } = this.pendingPullIntos;
    if (first === undefined) return;
    first.reader = "none";
    this.pendingPullIntos.removeAllButFirst();
  }

  /** ReadableByteStreamControllerClearAlgorithms */
  clearAlgorithms(): void {
    this.algorithms = nothingToRead;
    forgetSource(this.stream);
  }

  /** ReadableByteStreamControllerClearPendingPullIntos */
  #clearPullIntos(): void {
    this.#invalidateRequest();
    this.pendingPullIntos.clear();
  }

  /** ReadableByteStreamControllerClose */
  close(): void {
    if (this.isCloseRequested || this.stream.state !== "readable") return;
    if (this.queueTotalSize > 0) {
      this.isCloseRequested = true;
      return;
    }
    const { first } = this.pendingPullIntos;
    if (first !== undefined && first.bytesFilled % first.kind.elementSize !== 0) {
      const error = $makeTypeError(
        "Cannot close a ReadableByteStreamController while a BYOB read request is partially filled",
      );
      this.error(error);
      throw error;
    }
    this.clearAlgorithms();
    closeStream(this.stream);
  }

  /** ReadableByteStreamControllerError */
  error(reason: unknown): void {
    if (this.stream.state !== "readable") return;
    this.#clearPullIntos();
    resetQueue(this);
    this.clearAlgorithms();
    failStream(this.stream, reason);
  }

  /** ReadableByteStreamControllerEnqueue */
  enqueue({ buffer, byteOffset, byteLength }: Facts): void {
    const { stream } = this;
    if (this.isCloseRequested || stream.state !== "readable") return;
    if (isDetachedBuffer(buffer)) throw emptyChunk();
    const transferred = transferBuffer(buffer);
    const { first } = this.pendingPullIntos;
    if (first !== undefined) {
      if (isDetachedBuffer(first.buffer)) {
        $throwTypeError("Cannot enqueue after the pending BYOB request's buffer has been detached");
      }
      this.#invalidateRequest();
      first.buffer = transferBuffer(first.buffer);
      if (first.reader === "none") this.#enqueueDetachedPullInto(first);
    }
    const { reader } = stream;
    if (reader === undefined) {
      this.#enqueueBytes(transferred, byteOffset, byteLength);
    } else if (reader.isBYOB) {
      this.#enqueueBytes(transferred, byteOffset, byteLength);
      this.#commitAll(this.#fillPullIntos());
    } else {
      const { requests } = reader;
      while (requests.length > 0 && this.queueTotalSize > 0) this.#fulfillFromQueue(requests.shift());
      if (readRequestCount(stream) === 0) {
        this.#enqueueBytes(transferred, byteOffset, byteLength);
      } else {
        if (this.pendingPullIntos.length > 0) this.pendingPullIntos.shift();
        fulfillRequest(stream, false, new Uint8Array(transferred, byteOffset, byteLength), false);
      }
    }
    pullIfNeeded(this, true);
  }

  /** ReadableByteStreamControllerEnqueueChunkToQueue */
  #enqueueBytes(buffer: ArrayBuffer, byteOffset: number, byteLength: number): void {
    this.queue.push(new ByteChunk(buffer, byteOffset, byteLength));
    this.queueTotalSize += byteLength;
  }

  /** ReadableByteStreamControllerEnqueueClonedChunkToQueue */
  #enqueueClone(buffer: ArrayBuffer, byteOffset: number, byteLength: number): void {
    let clone: ArrayBuffer;
    try {
      clone = cloneBuffer(buffer, byteOffset, byteLength);
    } catch (error) {
      this.error(error);
      throw error;
    }
    this.#enqueueBytes(clone, 0, byteLength);
  }

  /** ReadableByteStreamControllerEnqueueDetachedPullIntoToQueue */
  #enqueueDetachedPullInto({ buffer, byteOffset, bytesFilled }: PullInto): void {
    if (bytesFilled > 0) this.#enqueueClone(buffer, byteOffset, bytesFilled);
    this.pendingPullIntos.shift();
  }

  /** ReadableByteStreamControllerFillReadRequestFromQueue */
  #fulfillFromQueue(request: ReadRequest): void {
    const { buffer, byteOffset, byteLength } = this.queue.shift();
    this.queueTotalSize -= byteLength;
    this.#afterRead();
    request.chunk(new Uint8Array(buffer, byteOffset, byteLength));
  }

  /** ReadableByteStreamControllerHandleQueueDrain */
  #afterRead(): void {
    if (this.queueTotalSize === 0 && this.isCloseRequested) {
      this.clearAlgorithms();
      closeStream(this.stream);
    } else {
      pullIfNeeded(this, true);
    }
  }

  /** ReadableByteStreamControllerFillPullIntoDescriptorFromQueue. Returns whether the descriptor is ready. */
  #fill(pullInto: PullInto): boolean {
    const { queue } = this;
    const maximum = $min(this.queueTotalSize, pullInto.byteLength - pullInto.bytesFilled);
    const filled = pullInto.bytesFilled + maximum;
    const aligned = filled - (filled % pullInto.kind.elementSize);
    const isReady = aligned >= pullInto.minimumFill;
    let remaining = isReady ? aligned - pullInto.bytesFilled : maximum;
    while (remaining > 0) {
      const head = queue.first!;
      const count = $min(remaining, head.byteLength);
      copyBytes(pullInto.buffer, pullInto.byteOffset + pullInto.bytesFilled, head.buffer, head.byteOffset, count);
      if (head.byteLength === count) {
        queue.shift();
      } else {
        head.byteOffset += count;
        head.byteLength -= count;
      }
      this.queueTotalSize -= count;
      pullInto.bytesFilled += count;
      remaining -= count;
    }
    return isReady;
  }

  /** ReadableByteStreamControllerProcessPullIntoDescriptorsUsingQueue */
  #fillPullIntos(): Queue<PullInto> {
    const filled = new Queue<PullInto>();
    const { pendingPullIntos } = this;
    while (pendingPullIntos.length > 0 && this.queueTotalSize > 0) {
      if (this.#fill(pendingPullIntos.first!)) filled.push(pendingPullIntos.shift());
    }
    return filled;
  }

  #commitAll(filled: Queue<PullInto>): void {
    while (filled.length > 0) this.#commit(filled.shift());
  }

  /** ReadableByteStreamControllerCommitPullIntoDescriptor */
  #commit(pullInto: PullInto): void {
    const { stream } = this;
    fulfillRequest(stream, pullInto.reader !== "default", viewOf(pullInto), stream.state === "closed");
  }

  /** ReadableByteStreamControllerPullInto */
  pullInto(facts: Facts, min: number, request: ReadRequest): void {
    const { stream, pendingPullIntos } = this;
    const { byteOffset, byteLength, kind } = facts;
    let buffer: ArrayBuffer;
    try {
      buffer = transferBuffer(facts.buffer);
    } catch (error) {
      request.error(error);
      return;
    }
    const pullInto = new PullInto(buffer, byteOffset, byteLength, min * kind.elementSize, kind, "byob");
    if (pendingPullIntos.length > 0) {
      stream.reader!.requests.push(request);
      pendingPullIntos.push(pullInto);
      return;
    }
    if (stream.state === "closed") {
      request.close(new kind.constructor(buffer, byteOffset, 0));
      return;
    }
    if (this.queueTotalSize > 0) {
      if (this.#fill(pullInto)) {
        const view = viewOf(pullInto);
        this.#afterRead();
        request.chunk(view);
        return;
      }
      if (this.isCloseRequested) {
        const error = $makeTypeError(
          "Cannot read into a view after close has been requested on the ReadableByteStreamController",
        );
        this.error(error);
        request.error(error);
        return;
      }
    }
    stream.reader!.requests.push(request);
    pendingPullIntos.push(pullInto);
    pullIfNeeded(this, true);
  }

  /** ReadableByteStreamControllerRespond */
  respond(bytesWritten: number): void {
    const first = this.pendingPullIntos.first!;
    if (this.stream.state === "closed") {
      if (bytesWritten !== 0) {
        $throwTypeError("A closed byte stream's BYOB request can only be responded to with 0 bytes written");
      }
    } else {
      if (bytesWritten === 0) {
        $throwTypeError("A readable byte stream's BYOB request cannot be responded to with 0 bytes written");
      }
      if (first.bytesFilled + bytesWritten > first.byteLength) {
        $throwRangeError("The number of bytes written exceeds the remaining length of the BYOB request's view");
      }
    }
    first.buffer = transferBuffer(first.buffer);
    this.#respond(first, bytesWritten);
  }

  /** ReadableByteStreamControllerRespondWithNewView */
  respondWithNewView(view: ArrayBufferView, { buffer, byteOffset, byteLength }: Facts): void {
    const first = this.pendingPullIntos.first!;
    if (this.stream.state === "closed") {
      if (byteLength !== 0) {
        $throwTypeError("A closed byte stream's BYOB request can only be responded to with a zero-length view");
      }
    } else if (byteLength === 0) {
      $throwTypeError("A readable byte stream's BYOB request cannot be responded to with a zero-length view");
    }
    const { bytesFilled } = first;
    if (first.byteOffset + bytesFilled !== byteOffset) {
      throw $ERR_INVALID_ARG_VALUE_RangeError("view", view, "must match the BYOB request's current write position");
    }
    if (first.bufferByteLength !== byteLengthOfAny(buffer)) {
      throw $ERR_INVALID_ARG_VALUE_RangeError("view", view, "must have the same buffer length as the BYOB request");
    }
    if (bytesFilled + byteLength > first.byteLength) {
      throw $ERR_INVALID_ARG_VALUE_RangeError("view", view, "must not exceed the remaining length of the BYOB request");
    }
    first.buffer = transferBuffer(buffer);
    this.#respond(first, byteLength);
  }

  /** ReadableByteStreamControllerRespondInternal */
  #respond(first: PullInto, bytesWritten: number): void {
    this.#invalidateRequest();
    if (this.stream.state === "closed") this.#respondWhenClosed(first);
    else this.#respondWhenReadable(first, bytesWritten);
    pullIfNeeded(this, true);
  }

  /** ReadableByteStreamControllerRespondInClosedState */
  #respondWhenClosed(first: PullInto): void {
    if (first.reader === "none") this.pendingPullIntos.shift();
    const filled = new Queue<PullInto>();
    const count = readIntoRequestCount(this.stream);
    while (filled.length < count) filled.push(this.pendingPullIntos.shift());
    this.#commitAll(filled);
  }

  /** ReadableByteStreamControllerRespondInReadableState */
  #respondWhenReadable(first: PullInto, bytesWritten: number): void {
    first.bytesFilled += bytesWritten;
    if (first.reader === "none") {
      this.#enqueueDetachedPullInto(first);
      this.#commitAll(this.#fillPullIntos());
      return;
    }
    if (first.bytesFilled < first.minimumFill) return;
    this.pendingPullIntos.shift();
    const remainder = first.bytesFilled % first.kind.elementSize;
    if (remainder > 0) {
      this.#enqueueClone(first.buffer, first.byteOffset + first.bytesFilled - remainder, remainder);
      first.bytesFilled -= remainder;
    }
    const filled = this.#fillPullIntos();
    this.#commit(first);
    this.#commitAll(filled);
  }

  drainInto(chunks: unknown[]): number {
    const { queue, queueTotalSize: size } = this;
    while (queue.length > 0) {
      const { buffer, byteOffset, byteLength } = queue.shift();
      $putByValDirect(chunks, chunks.length, new Uint8Array(buffer, byteOffset, byteLength));
    }
    resetQueue(this);
    afterDrain(this, size);
    return size;
  }
}

/** ReadableByteStreamControllerConvertPullIntoDescriptor */
function viewOf({ buffer, byteOffset, bytesFilled, kind }: PullInto): ArrayBufferView {
  return new kind.constructor(transferBuffer(buffer), byteOffset, bytesFilled / kind.elementSize);
}

/** Of a buffer that a program chose. A SharedArrayBuffer has no length that fits. */
const byteLengthOfAny = (buffer: ArrayBuffer): number =>
  isSharedBuffer(buffer) ? byteLengthOfSharedBuffer.$call(buffer) : byteLengthOfBuffer(buffer);

const emptyChunk = () => $ERR_INVALID_STATE_TypeError("chunk ArrayBuffer is zero-length or detached");

/** CreateReadableByteStream */
function createByteStream(algorithms: SourceAlgorithms): Readable {
  const stream = new Readable();
  const controller = new ByteController(stream, algorithms, 0, undefined);
  reactToStart(undefined, controllerStarted, controllerFailed, controller);
  return stream;
}

function ReadableByteStreamController() {
  throwIllegalConstructor();
}

function toByteController(value: unknown): ByteController {
  const controller = byteControllerBrand.of(value);
  if (controller === undefined) throw $ERR_INVALID_THIS("ReadableByteStreamController");
  return controller;
}

function throwIfClosed({ isCloseRequested, stream }: ByteController): void {
  if (isCloseRequested || stream.state !== "readable") {
    throw $ERR_INVALID_STATE_TypeError("ReadableStream is already closed");
  }
}

const viewNames = ["Buffer", "TypedArray", "DataView"];

const byteControllerPrototype = {
  constructor: ReadableByteStreamController,
  get byobRequest(): object | null {
    return toByteController(this).byobRequestFacade;
  },
  get desiredSize(): number | null {
    return toByteController(this).desiredSize;
  },
  close(): void {
    const controller = toByteController(this);
    throwIfClosed(controller);
    controller.close();
  },
  enqueue(chunk: ArrayBufferView): void {
    const controller = toByteController(this);
    if ($argumentCount() < 1) $throwTypeError("Not enough arguments");
    if (!isView(chunk)) throw $ERR_INVALID_ARG_TYPE("buffer", viewNames, chunk);
    const facts = new ViewFacts(chunk);
    if (isSharedBuffer(facts.buffer)) {
      $throwTypeError("ReadableByteStreamController.enqueue does not accept a view over a SharedArrayBuffer");
    }
    if (facts.byteLength === 0) throw emptyChunk();
    throwIfClosed(controller);
    controller.enqueue(facts);
  },
  error(reason: unknown = undefined): void {
    toByteController(this).error(reason);
  },
};

defineInterface(ReadableByteStreamController, byteControllerPrototype, value =>
  byteControllerBrand.of(value) === undefined ? undefined : {},
);

function ReadableStreamBYOBRequest() {
  throwIllegalConstructor();
}

function toByobRequest(value: unknown): BYOBRequest {
  const request = byobRequestBrand.of(value);
  if (request === undefined) throw $ERR_INVALID_THIS("ReadableStreamBYOBRequest");
  return request;
}

function controllerOf({ controller }: BYOBRequest): ByteController {
  if (controller === undefined) throw $ERR_INVALID_STATE_TypeError("This BYOB request has been invalidated");
  return controller;
}

const byobRequestPrototype = {
  constructor: ReadableStreamBYOBRequest,
  get view(): Uint8Array | null {
    return toByobRequest(this).view ?? null;
  },
  respond(bytesWritten: number): void {
    const request = toByobRequest(this);
    const count = toUnsignedLongLong(bytesWritten);
    const controller = controllerOf(request);
    if (isDetachedBuffer(new ViewFacts(request.view!).buffer)) {
      throw $ERR_INVALID_STATE_TypeError(
        "Cannot respond to a ReadableStreamBYOBRequest whose view has a detached ArrayBuffer",
      );
    }
    controller.respond(count);
  },
  respondWithNewView(view: ArrayBufferView): void {
    const request = toByobRequest(this);
    if (!isView(view)) throw $ERR_INVALID_ARG_TYPE("view", viewNames, view);
    const controller = controllerOf(request);
    const facts = new ViewFacts(view);
    if (!isSharedBuffer(facts.buffer) && isDetachedBuffer(facts.buffer)) {
      throw $ERR_INVALID_STATE_TypeError("Cannot respond with a view whose ArrayBuffer is detached");
    }
    controller.respondWithNewView(view, facts);
  },
};

defineInterface(ReadableStreamBYOBRequest, byobRequestPrototype, value => {
  const request = byobRequestBrand.of(value);
  return request && { view: request.view ?? null, controller: request.controller?.facade };
});

const ReadableStreamBYOBReader = constructorOf(function ReadableStreamBYOBReader(
  this: Function | undefined,
  stream: unknown,
) {
  if (this === undefined) throwCalledWithoutNew("ReadableStreamBYOBReader");
  const readable = readableBrand.of(stream);
  if (readable === undefined) {
    $throwTypeError("ReadableStreamBYOBReader constructor requires a ReadableStream as its first argument");
  }
  const object = createFrom(this, byobReaderPrototype);
  byobReaderBrand.attach(object, new BYOBReader(readable));
  return object;
});

function createBYOBReader(stream: Readable): object {
  const reader = new BYOBReader(stream);
  const facade = create(byobReaderPrototype) as object;
  byobReaderBrand.attach(facade, reader);
  return facade;
}

const wrongReader = (method: string) =>
  $makeTypeError(`ReadableStreamBYOBReader.prototype.${method} can only be called on a ReadableStreamBYOBReader`);

function readInto(reader: BYOBReader, view: ArrayBufferView, options: any): Promise<unknown> {
  if (!isView(view)) $throwTypeError("ReadableStreamBYOBReader.prototype.read requires an ArrayBufferView");
  let min = 1;
  if (options != null) {
    if (!$isObject(options)) $throwTypeError("ReadableStreamBYOBReader.prototype.read options must be an object");
    const given = (options as any).min;
    if (given !== undefined) min = toUnsignedLongLong(given);
  }
  const facts = new ViewFacts(view);
  const { buffer, byteLength, kind } = facts;
  if (byteLength === 0) {
    throw $ERR_INVALID_STATE_TypeError("The view passed to read() must have a non-zero byteLength");
  }
  if (min === 0) $throwTypeError("The 'min' option must be greater than 0");
  if (min > byteLength / kind.elementSize) {
    $throwRangeError("The 'min' option cannot be larger than the view passed to read()");
  }
  if (reader.stream === undefined) throw notAttached();
  const promise = $newPromise();
  reader.read(facts, min, new PromiseRequest(promise));
  return promise;
}

const byobReaderPrototype = {
  constructor: ReadableStreamBYOBReader,
  get closed(): Promise<void> {
    const reader = byobReaderBrand.of(this);
    return reader !== undefined
      ? reader.closedPromise
      : rejectedWith($makeTypeError("The 'closed' getter can only be used on a ReadableStreamBYOBReader"));
  },
  cancel(reason: unknown = undefined): Promise<unknown> {
    const reader = byobReaderBrand.of(this);
    if (reader === undefined) return rejectedWith(wrongReader("cancel"));
    if (reader.stream === undefined) return rejectedWith(notAttached());
    return reader.cancel(reason);
  },
  read(view: ArrayBufferView, options: any = undefined): Promise<unknown> {
    const reader = byobReaderBrand.of(this);
    if (reader === undefined) return rejectedWith(wrongReader("read"));
    try {
      return readInto(reader, view, options);
    } catch (error) {
      return rejectedWith(error);
    }
  },
  releaseLock(): void {
    const reader = byobReaderBrand.of(this);
    if (reader === undefined) throw $ERR_INVALID_THIS("ReadableStreamBYOBReader");
    if (reader.stream !== undefined) reader.release();
  },
};

defineInterface(ReadableStreamBYOBReader, byobReaderPrototype, value => {
  const reader = byobReaderBrand.of(value);
  return (
    reader && {
      stream: reader.stream?.facade,
      readIntoRequests: reader.requests.length,
      close: reader.closedPromise,
    }
  );
});

export default {
  ReadableByteStreamController,
  ReadableStreamBYOBRequest,
  ReadableStreamBYOBReader,
  ByteController,
  BYOBReader,
  createByteStream,
  createBYOBReader,
};
