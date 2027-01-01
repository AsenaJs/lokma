/**
 * What glue/streams_bun.c calls for Rust and for `Bun.readableStreamTo*`. Values come in and go out as the program sees
 * them. The questions that Rust asks often (is it disturbed, is it locked, whose source is it) never get here: C reads the
 * fields of the stream.
 */
const { native, markAsHandled, wrongType } = require("internal/webstreams/shared") as typeof import("./shared").default;
const {
  readableBrand,
  nothingToRead,
  createStream,
  acquireReader,
  closeStream,
  closeIfReadable,
  failStream,
  errorStream,
  cancelStream,
  takeAsBody,
  teeStream,
} = require("internal/webstreams/readable") as typeof import("./readable").default;

type Readable = InstanceType<typeof import("./readable").default.Readable>;
type DefaultController = InstanceType<typeof import("./readable").default.DefaultController>;
type Consumers = typeof import("./consumers").default;

const natives = () => require("internal/webstreams/native") as typeof import("./native").default;
const sinks = () => require("internal/webstreams/sink") as typeof import("./sink").default;

const createEmpty = (): Readable => createStream(nothingToRead, undefined);

/** For a value that Rust knows to be a stream. */
const internalOf = (value: unknown): Readable => readableBrand.of(value)!;

/** A consumer that takes what a program gives it. */
const consumer =
  <Name extends keyof Consumers>(name: Name) =>
  (value: unknown, contentType: unknown): unknown => {
    const stream = readableBrand.of(value);
    if (stream === undefined) throw wrongType("stream", "ReadableStream", value);
    const consumers = require("internal/webstreams/consumers") as Consumers;
    return (consumers[name] as (stream: Readable, contentType: unknown) => unknown)(stream, contentType);
  };

function tee(value: unknown): [object, object] {
  const branches = teeStream(internalOf(value), true);
  return [branches[0].facade, branches[1].facade];
}

/** The reason is an AbortError. Who consumes a stream without a reader ends it himself. */
function abort(value: unknown): void {
  const stream = internalOf(value);
  if (stream.reader === undefined) return;
  const controller = native.createAbortController();
  native.abort(controller, undefined);
  markAsHandled(cancelStream(stream, native.abortReason(native.signalOf(controller))));
}

/** Rust took all bytes of a stream that nothing has started. */
function closeConsumed(value: unknown): void {
  const stream = internalOf(value);
  takeAsBody(stream);
  closeIfReadable(stream);
}

function createClosed(): object {
  const stream = createEmpty();
  closeStream(stream);
  return stream.facade;
}

/** Locked, in place of the stream of a body that is or was read. `isConsumed`: to its end. */
function createUsed(isConsumed: boolean): object {
  const stream = createEmpty();
  if (isConsumed) {
    stream.isDisturbed = true;
    closeStream(stream);
  }
  acquireReader(stream);
  return stream.facade;
}

function createErrored(reason: unknown): object {
  const stream = createEmpty();
  failStream(stream, reason);
  return stream.facade;
}

function createOfText(text: unknown): object {
  const stream = createEmpty();
  const controller = stream.controller as DefaultController;
  if (typeof text === "string" && text.length > 0) controller.enqueue(text);
  controller.close();
  return stream.facade;
}

function textStream(value: unknown): object {
  const stream = readableBrand.of(value);
  if (stream === undefined) $throwTypeError("Expected a ReadableStream");
  return (require("internal/webstreams/text") as typeof import("./text").default)(stream).facade;
}

export default {
  createNativeStream: (handle: object, isText: boolean): object => natives().createNativeStream(handle, isText).facade,
  /** For native code that is about to change a stream that sleeps. */
  awaken: (value: unknown): void => void internalOf(value),
  createFromAsyncIterable: (iterable: object): object =>
    (require("internal/webstreams/iterable") as typeof import("./iterable").default)(iterable).facade,
  createClosed,
  createUsed,
  createErrored,
  createOfText,
  textStream,
  tee,
  abort,
  cancel: (value: unknown, reason: unknown): void => void markAsHandled(cancelStream(internalOf(value), reason)),
  error: (value: unknown, reason: unknown): void => errorStream(internalOf(value), reason),
  close: (value: unknown): void => closeIfReadable(internalOf(value)),
  closeConsumed,
  sourceClosed: (adapter: object): void => natives().sourceClosed(adapter),
  assignToStream: (sink: object, stream: unknown): unknown => sinks().assignToStream(sink, stream),
  sinkClosed: (...args: Parameters<ReturnType<typeof sinks>["sinkClosed"]>): void => sinks().sinkClosed(...args),
  sinkReady: (source: unknown, stream: unknown): void => sinks().sinkReady(source, stream),
  codecDelivered: (...args: Parameters<typeof import("./codec").default.delivered>): void =>
    (require("internal/webstreams/codec") as typeof import("./codec").default).delivered(...args),
  toText: consumer("toText"),
  toArray: consumer("toArray"),
  toArrayBuffer: consumer("toArrayBuffer"),
  toBytes: consumer("toBytes"),
  toJSON: consumer("toJSON"),
  toBlob: consumer("toBlob"),
  toFormData: consumer("toFormData"),
  toBodyBlob: consumer("toBodyBlob"),
};
