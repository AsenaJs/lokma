/** `textStream()` of a body: a stream of strings that reads a stream of bytes. */
import type { ReadableController, ReadRequest, SourceAlgorithms } from "./readable";

const { native, resolvedWith, isView, isArrayBuffer, markAsHandled, defineMember, originalDecoding } =
  require("internal/webstreams/shared") as typeof import("./shared").default;
const { createStream, acquireReader, cancelStreamLater, startLazySource, pullIfNeeded } =
  require("internal/webstreams/readable") as typeof import("./readable").default;

const { defer, isStackLow } = native;

type Readable = InstanceType<typeof import("./readable").default.Readable>;
type DefaultController = InstanceType<typeof import("./readable").default.DefaultController>;
type DefaultReader = InstanceType<typeof import("./readable").default.DefaultReader>;

const unfinished = { stream: true };

/** Decodes UTF-8 and leaves out one byte order mark at the start. */
class TextSource implements SourceAlgorithms {
  readonly #reader: DefaultReader;
  readonly #decoder = new (originalDecoding().Decoder)();
  declare readonly linksAnotherStream: true;
  static {
    defineMember(this.prototype, "linksAnotherStream", true);
  }

  constructor(reader: DefaultReader) {
    this.#reader = reader;
  }

  pull(controller: ReadableController): undefined {
    this.#reader.read(new TextRequest(this, controller as DefaultController));
  }

  cancel(reason: unknown): Promise<unknown> {
    const reader = this.#reader;
    const { stream } = reader;
    if (stream === undefined) return resolvedWith(undefined);
    if (stream.state === "readable" && isStackLow()) {
      const result = $newPromise();
      defer(cancelReader, { reader, result }, reason);
      return result;
    }
    const cancelled = reader.cancel(reason);
    reader.release();
    return cancelled;
  }

  deliver(controller: DefaultController, chunk: unknown): void {
    if (!controller.canCloseOrEnqueue) return;
    if (!isBufferSource(chunk)) {
      const error = $makeTypeError("Body.textStream() received a chunk that is not a BufferSource");
      controller.error(error);
      markAsHandled(this.#reader.cancel(error));
      this.release();
      return;
    }
    const text = originalDecoding().decode.$call(this.#decoder, chunk, unfinished);
    if (text.length > 0) controller.enqueue(text);
    else pullIfNeeded(controller, true);
  }

  close(controller: DefaultController): void {
    if (!controller.canCloseOrEnqueue) return;
    const text = originalDecoding().decode.$call(this.#decoder);
    if (text.length > 0) controller.enqueue(text);
    controller.close();
    this.release();
  }

  release(): void {
    if (this.#reader.stream !== undefined) this.#reader.release();
  }
}

/** A detached buffer is a BufferSource without bytes. */
const isBufferSource = (chunk: unknown): chunk is Bun.BufferSource =>
  isView(chunk) || isArrayBuffer(chunk) || isSharedArrayBuffer(chunk);

const getSharedByteLength = Object.getOwnPropertyDescriptor(SharedArrayBuffer.prototype, "byteLength")!.get!;

function isSharedArrayBuffer(value: unknown): boolean {
  try {
    getSharedByteLength.$call(value);
    return true;
  } catch {
    return false;
  }
}

function cancelReader({ reader, result }: { reader: DefaultReader; result: Promise<unknown> }, reason: unknown): void {
  const { stream } = reader;
  if (stream === undefined) {
    $resolvePromise(result, undefined);
    return;
  }
  const cancelled = cancelStreamLater(stream, reason);
  reader.release();
  $resolvePromise(result, cancelled);
}

const closeText = (request: TextRequest) => request.closeNow();
const failText = (request: TextRequest, reason: unknown) => request.failNow(reason);

class TextRequest implements ReadRequest {
  next: ReadRequest | undefined = undefined;
  readonly #source: TextSource;
  readonly #controller: DefaultController;
  declare readonly awaited: undefined;
  static {
    defineMember(this.prototype, "awaited", undefined);
  }

  constructor(source: TextSource, controller: DefaultController) {
    this.#source = source;
    this.#controller = controller;
  }

  chunk(chunk: unknown): void {
    this.#source.deliver(this.#controller, chunk);
  }

  close(): void {
    if (isStackLow()) defer(closeText, this);
    else this.closeNow();
  }

  error(reason: unknown): void {
    if (isStackLow()) defer(failText, this, reason);
    else this.failNow(reason);
  }

  closeNow(): void {
    this.#source.close(this.#controller);
  }

  failNow(reason: unknown): void {
    this.#controller.error(reason);
    this.#source.release();
  }
}

/** Locks `source` and gives the stream of its text. */
export default function textStreamOf(source: Readable): Readable {
  startLazySource(source);
  return createStream(new TextSource(acquireReader(source)), undefined, 0);
}
