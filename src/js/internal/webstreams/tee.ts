/** ReadableStreamDefaultTee and ReadableByteStreamTee. */
import type { ReadableController, ReadRequest, SourceAlgorithms } from "./readable";

const { native, noop, cloneAsUint8Array, ViewFacts, defineMember } =
  require("internal/webstreams/shared") as typeof import("./shared").default;
const { Readable, createStream, acquireReader, cancelStream, cancelStreamLater } =
  require("internal/webstreams/readable") as typeof import("./readable").default;

type Readable = InstanceType<typeof Readable>;
type Default = InstanceType<typeof import("./readable").default.DefaultController>;
type Bytes = InstanceType<typeof import("./bytes").default.ByteController>;

const { react, defer, isStackLow } = native;

/** What the two branches of a tee share. `C` is the controller of a branch. */
abstract class Tee<C extends ReadableController & { close(): void }> {
  readonly stream: Readable;
  reader: NonNullable<Readable["reader"]>;
  isReading = false;
  readsAgainFor1 = false;
  readsAgainFor2 = false;
  isCanceled1 = false;
  isCanceled2 = false;
  #reason1: unknown = undefined;
  #reason2: unknown = undefined;
  branch1: Readable = undefined as any;
  branch2: Readable = undefined as any;
  readonly cancelPromise = $newPromise();

  constructor(stream: Readable) {
    this.stream = stream;
    this.reader = acquireReader(stream);
  }

  abstract pull(isSecond: boolean): void;

  /** A branch that native code has read to its end has no controller any more. */
  get controller1(): C | undefined {
    return this.branch1.controller as C | undefined;
  }

  get controller2(): C | undefined {
    return this.branch2.controller as C | undefined;
  }

  cancel(isSecond: boolean, reason: unknown): Promise<unknown> {
    if (isSecond) {
      this.isCanceled2 = true;
      this.#reason2 = reason;
    } else {
      this.isCanceled1 = true;
      this.#reason1 = reason;
    }
    if (isSecond ? this.isCanceled1 : this.isCanceled2) {
      const reasons = [this.#reason1, this.#reason2];
      if (this.stream.state === "readable" && isStackLow()) defer(cancelSource, this, reasons);
      else $resolvePromise(this.cancelPromise, cancelStream(this.stream, reasons));
    }
    return this.cancelPromise;
  }

  /** The source has failed, or a chunk could not be given to both branches. */
  fail(reason: unknown, isSecondFirst = false): void {
    (isSecondFirst ? this.controller2 : this.controller1)?.error(reason);
    (isSecondFirst ? this.controller1 : this.controller2)?.error(reason);
  }

  /** The chunk is lost for one branch: both end with the error, and the source is cancelled. */
  abort(error: unknown, isSecondFirst = false): void {
    this.fail(error, isSecondFirst);
    $resolvePromise(this.cancelPromise, cancelStream(this.stream, error));
  }

  settleCancel(): void {
    if (!this.isCanceled1 || !this.isCanceled2) $resolvePromise(this.cancelPromise, undefined);
  }

  closeBranches(): void {
    if (!this.isCanceled1) this.controller1?.close();
    if (!this.isCanceled2) this.controller2?.close();
  }

  /** The chunk is delivered. Pulls for a branch that asked in the meantime. */
  didRead(): void {
    this.isReading = false;
    if (this.readsAgainFor1) this.pull(false);
    else if (this.readsAgainFor2) this.pull(true);
  }

  /** Errors both branches with the stream, as long as `reader` is the one of this tee. */
  followErrors(reader: NonNullable<Readable["reader"]>): void {
    react(reader.closedPromise, noop, reason => {
      if (reader !== this.reader) return;
      this.fail(reason);
      this.settleCancel();
    });
  }
}

function cancelSource(tee: Tee<any>, reasons: unknown[]): void {
  $resolvePromise(tee.cancelPromise, cancelStreamLater(tee.stream, reasons));
}

/** The source of a branch. */
class Branch implements SourceAlgorithms {
  readonly #tee: Tee<any>;
  readonly #isSecond: boolean;
  declare readonly linksAnotherStream: true;
  static {
    defineMember(this.prototype, "linksAnotherStream", true);
  }

  constructor(tee: Tee<any>, isSecond: boolean) {
    this.#tee = tee;
    this.#isSecond = isSecond;
  }

  pull(): undefined {
    this.#tee.pull(this.#isSecond);
  }

  cancel(reason: unknown): Promise<unknown> {
    return this.#tee.cancel(this.#isSecond, reason);
  }
}

class DefaultTee extends Tee<Default> {
  pull(): void {
    if (this.isReading) {
      this.readsAgainFor1 = true;
      return;
    }
    this.isReading = true;
    (this.reader as ReturnType<typeof acquireReader>).read(new TeeRequest(this));
  }

  deliver(chunk: unknown): void {
    this.readsAgainFor1 = false;
    try {
      if (!this.isCanceled1) this.controller1?.enqueue(chunk);
      if (!this.isCanceled2) this.controller2?.enqueue(chunk);
    } catch (error) {
      this.abort(error);
      return;
    }
    this.didRead();
  }

  close(): void {
    this.isReading = false;
    this.closeBranches();
    this.settleCancel();
  }
}

class ByteTee extends Tee<Bytes> {
  pull(isSecond: boolean): void {
    if (this.isReading) {
      if (isSecond) this.readsAgainFor2 = true;
      else this.readsAgainFor1 = true;
      return;
    }
    this.isReading = true;
    const request = (isSecond ? this.controller2 : this.controller1)!.byobRequest;
    if (request === undefined) this.#readChunk();
    else this.#readInto(request.view!, isSecond);
  }

  /** pullWithDefaultReader */
  #readChunk(): void {
    if (this.reader.isBYOB) {
      this.reader.release();
      this.reader = acquireReader(this.stream);
      this.followErrors(this.reader);
    }
    (this.reader as ReturnType<typeof acquireReader>).read(new TeeRequest(this));
  }

  /** pullWithBYOBReader */
  #readInto(view: Uint8Array, isForSecond: boolean): void {
    if (!this.reader.isBYOB) {
      const { BYOBReader } = require("internal/webstreams/bytes") as typeof import("./bytes").default;
      this.reader.release();
      this.reader = new BYOBReader(this.stream);
      this.followErrors(this.reader);
    }
    (this.reader as InstanceType<typeof import("./bytes").default.BYOBReader>).read(
      new ViewFacts(view),
      1,
      new TeeIntoRequest(this, isForSecond),
    );
  }

  deliver(chunk: Uint8Array): void {
    this.readsAgainFor1 = false;
    this.readsAgainFor2 = false;
    try {
      const second = this.isCanceled1 || this.isCanceled2 ? chunk : cloneAsUint8Array(chunk);
      if (!this.isCanceled1) this.controller1?.enqueue(new ViewFacts(chunk));
      if (!this.isCanceled2) this.controller2?.enqueue(new ViewFacts(second));
    } catch (error) {
      this.abort(error);
      return;
    }
    this.didRead();
  }

  /**
   * The chunk lies in the buffer that the reader of one branch gave. The other branch gets a copy. If that fails, the
   * branch of this reader is errored first.
   */
  deliverInto(chunk: ArrayBufferView, isForSecond: boolean): void {
    this.readsAgainFor1 = false;
    this.readsAgainFor2 = false;
    const { byob, other, isBYOBCanceled, isOtherCanceled } = this.#sides(isForSecond);
    let clone: Uint8Array | undefined;
    if (!isOtherCanceled) {
      try {
        clone = cloneAsUint8Array(chunk);
      } catch (error) {
        this.abort(error, isForSecond);
        return;
      }
    }
    if (!isBYOBCanceled) byob?.respondWithNewView(chunk, new ViewFacts(chunk));
    if (clone !== undefined) {
      try {
        other?.enqueue(new ViewFacts(clone));
      } catch (error) {
        this.abort(error, isForSecond);
        return;
      }
    }
    this.didRead();
  }

  close(): void {
    this.isReading = false;
    this.closeBranches();
    const { controller1, controller2 } = this;
    if (controller1 !== undefined && controller1.pendingPullIntos.length > 0) controller1.respond(0);
    if (controller2 !== undefined && controller2.pendingPullIntos.length > 0) controller2.respond(0);
    this.settleCancel();
  }

  closeInto(chunk: ArrayBufferView | undefined, isForSecond: boolean): void {
    this.isReading = false;
    const { byob, other, isBYOBCanceled, isOtherCanceled } = this.#sides(isForSecond);
    if (!isBYOBCanceled) byob?.close();
    if (!isOtherCanceled) other?.close();
    if (chunk !== undefined) {
      if (!isBYOBCanceled) byob?.respondWithNewView(chunk, new ViewFacts(chunk));
      if (!isOtherCanceled && other !== undefined && other.pendingPullIntos.length > 0) other.respond(0);
    }
    this.settleCancel();
  }

  #sides(isForSecond: boolean) {
    const { controller1, controller2, isCanceled1, isCanceled2 } = this;
    return isForSecond
      ? { byob: controller2, other: controller1, isBYOBCanceled: isCanceled2, isOtherCanceled: isCanceled1 }
      : { byob: controller1, other: controller2, isBYOBCanceled: isCanceled1, isOtherCanceled: isCanceled2 };
  }
}

const deliver = (tee: DefaultTee | ByteTee, chunk: any) => tee.deliver(chunk);
const close = (tee: DefaultTee | ByteTee) => tee.close();

/** The read request of a tee. A chunk is delivered in a microtask, so that an error of the source comes first. */
class TeeRequest implements ReadRequest {
  next: ReadRequest | undefined = undefined;
  readonly #tee: DefaultTee | ByteTee;
  declare readonly awaited: undefined;
  static {
    defineMember(this.prototype, "awaited", undefined);
  }

  constructor(tee: DefaultTee | ByteTee) {
    this.#tee = tee;
  }

  chunk(chunk: unknown): void {
    defer(deliver, this.#tee, chunk);
  }

  close(): void {
    if (isStackLow()) defer(close, this.#tee);
    else this.#tee.close();
  }

  error(): void {
    this.#tee.isReading = false;
  }
}

const deliverInto = (request: TeeIntoRequest, chunk: ArrayBufferView) => request.deliver(chunk);
const closeInto = (request: TeeIntoRequest, chunk: ArrayBufferView | undefined) => request.closeNow(chunk);

/** The read-into request of a byte tee. */
class TeeIntoRequest implements ReadRequest {
  next: ReadRequest | undefined = undefined;
  readonly #tee: ByteTee;
  readonly #isForSecond: boolean;
  declare readonly awaited: undefined;
  static {
    defineMember(this.prototype, "awaited", undefined);
  }

  constructor(tee: ByteTee, isForSecond: boolean) {
    this.#tee = tee;
    this.#isForSecond = isForSecond;
  }

  deliver(chunk: ArrayBufferView): void {
    this.#tee.deliverInto(chunk, this.#isForSecond);
  }

  closeNow(chunk: ArrayBufferView | undefined): void {
    this.#tee.closeInto(chunk, this.#isForSecond);
  }

  chunk(chunk: ArrayBufferView): void {
    defer(deliverInto, this, chunk);
  }

  close(chunk?: ArrayBufferView): void {
    if (isStackLow()) defer(closeInto, this, chunk);
    else this.closeNow(chunk);
  }

  error(): void {
    this.#tee.isReading = false;
  }
}

function teeDefault(stream: Readable): [Readable, Readable] {
  const tee = new DefaultTee(stream);
  tee.branch1 = createStream(new Branch(tee, false), undefined);
  tee.branch2 = createStream(new Branch(tee, true), undefined);
  tee.followErrors(tee.reader);
  return [tee.branch1, tee.branch2];
}

function teeBytes(stream: Readable): [Readable, Readable] {
  const { createByteStream } = require("internal/webstreams/bytes") as typeof import("./bytes").default;
  const tee = new ByteTee(stream);
  tee.branch1 = createByteStream(new Branch(tee, false));
  tee.branch2 = createByteStream(new Branch(tee, true));
  tee.followErrors(tee.reader);
  return [tee.branch1, tee.branch2];
}

export default { teeDefault, teeBytes };
