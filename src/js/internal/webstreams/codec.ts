/**
 * CompressionStream, DecompressionStream, TextEncoderStream and TextDecoderStream: a TransformStream with a native codec
 * as its transformer.
 */
import type { SinkBinding } from "./sink";
import type { Brand } from "./shared";
import type { TransformAlgorithms } from "./transform";

/** The state of a compressor or a decompressor in Rust. */
type Coder = object;

/** What glue/streams_bun.c offers for `CompressionStreamCoder` of Rust. */
export interface CodecBinding {
  /** Nothing: it cannot be set up. `format` is an index of `formats`, `highWaterMark` bounds the output of a step. */
  createCoder(format: number, isDecoder: boolean, highWaterMark: number, level: number | undefined): Coder | undefined;
  /**
   * One step. Only the first step of a chunk gets its bytes, and `isLast` ends the stream. `more[0]` tells whether the
   * chunk needs another step. Returns the output, or what `write` of the sink returned.
   */
  step(coder: Coder, bytes: Bytes | undefined, isLast: boolean, sink: object | undefined, more: boolean[]): unknown;
  /** The same on another thread. `codec.delivered()` gets the output. */
  stepOffThread(coder: Coder, codec: object, bytes: Bytes | undefined, isLast: boolean): void;
  release(coder: Coder): void;
  /** `text` without its last unit if that is the first half of a surrogate pair. */
  withoutOpenPair(text: string): string;
}

type Bytes = ArrayBuffer | ArrayBufferView;

const native = $cpp("glue/streams_bun.c", "createCodecBinding") as CodecBinding;
const {
  resolvedWith,
  rejectedWith,
  markAsHandled,
  isView,
  ViewFacts,
  isArrayBuffer,
  isSharedBuffer,
  isDetachedBuffer,
  toStrategy,
  highWaterMarkOf,
  createBrand,
  defineInterface,
  throwCalledWithoutNew,
  wrongType,
  constructorOf,
  createFrom,
  originalDecoding,
} = require("internal/webstreams/shared") as typeof import("./shared").default;
const { Transform } = require("internal/webstreams/transform") as typeof import("./transform").default;
const {
  native: { concatenate, byteLengthOf },
} = require("internal/webstreams/direct") as typeof import("./direct").default;

const { trunc } = Math;
type Transform = InstanceType<typeof Transform>;
type TransformController = Transform["controller"];

/** Makes `facade` a TransformStream. The readable side holds one chunk, so the first write ends without a reader. */
function attachTransform(facade: object, algorithms: TransformAlgorithms): Transform {
  const started = $newPromise();
  const transform = new Transform(facade, algorithms, started, 1, undefined, 1, undefined);
  $resolvePromise(started, undefined);
  return transform;
}

/** Whether a sink of Rust wants no more for now. */
function isSinkFull(written: unknown): boolean {
  if (typeof written === "number") return written < 0;
  if (!$isPromise(written)) return false;
  markAsHandled(written);
  return $peekPromiseStatus(written) === 0;
}

/** A codec that makes bytes. A pump that reads its stream for a sink of Rust lets it write to the sink. */
abstract class ByteCodec implements TransformAlgorithms {
  protected transformStream: Transform = undefined as any;
  /** Gets the output in place of the readable side. */
  protected sink: object | undefined = undefined;
  protected writeToSink: SinkBinding["write"] = undefined as any;
  /** What `transform` or `flush` returned when it filled the sink. */
  protected whenSinkIsReady: Promise<void> | undefined = undefined;

  attachTo(facade: object): Transform {
    const transform = (this.transformStream = attachTransform(facade, this));
    transform.codec = transform.readable.codec = transform.writable.codec = this;
    return transform;
  }

  abstract transform(chunk: unknown, controller: TransformController): Promise<unknown>;
  abstract flush(controller: TransformController): Promise<unknown>;

  cancel(): Promise<unknown> {
    return resolvedWith(undefined);
  }

  /** Whether the output of a chunk did not fit yet. The one who takes the output asks for the rest with `resume`. */
  abstract get isPending(): boolean;
  abstract resume(): void;
  /** Nobody takes the rest of the chunk. The write ends all the same. */
  abstract abandon(): void;
  /** No chunk comes any more. */
  abstract release(): void;

  get hasSink(): boolean {
    return this.sink !== undefined;
  }

  attachSink(sink: object, write: SinkBinding["write"]): void {
    this.sink = sink;
    this.writeToSink = write;
  }

  /** The sink takes nothing any more. */
  detachSink(): void {
    this.sink = undefined;
    this.#settleSinkIsReady();
    this.abandon();
  }

  sinkReady(): void {
    if (this.whenSinkIsReady !== undefined) this.#settleSinkIsReady();
    else if (this.isPending) this.resume();
  }

  #settleSinkIsReady(): void {
    const promise = this.whenSinkIsReady;
    this.whenSinkIsReady = undefined;
    if (promise !== undefined) $resolvePromise(promise, undefined);
  }
}

const offThreadThreshold = 128 * 1024;

const enum Outcome {
  Done,
  /** The last write filled the sink. */
  DoneAndFull,
  /** The rest waits for `resume`, or somebody has given it up. */
  Pending,
}

/**
 * Steps chunks through a coder. A step gives no more than the highWaterMark, so a chunk can need many: its promise stays
 * pending, and whoever takes the output asks for the next step. A large chunk runs on another thread.
 */
class CompressionCodec extends ByteCodec {
  /** Nothing once it is released: it can have hundreds of KB. */
  #coder: Coder | undefined;
  /** What `transform` or `flush` returned for the chunk that has not ended. */
  #chunk: Promise<void> | undefined = undefined;
  #isChunkOffThread = false;
  #isStepOffThread = false;
  /** A step runs, and what it calls can release the codec. */
  #isInUse = false;
  #isToBeReleased = false;
  readonly #more = [false];

  constructor(coder: Coder) {
    super();
    this.#coder = coder;
  }

  get isPending(): boolean {
    return this.#chunk !== undefined;
  }

  transform(chunk: unknown): Promise<unknown> {
    try {
      return this.#run(bytesOf(chunk), false);
    } catch (error) {
      return rejectedWith(error);
    }
  }

  flush(): Promise<unknown> {
    return this.#run(undefined, true);
  }

  #run(bytes: Bytes | undefined, isLast: boolean): Promise<unknown> {
    if (this.#coder === undefined || this.#isToBeReleased) {
      return rejectedWith(
        $makeTypeError(
          "Cannot enqueue a chunk into a TransformStream whose readable side is closed or has already requested close",
        ),
      );
    }
    if (bytes !== undefined && byteLengthOf(bytes) > offThreadThreshold) {
      this.#isChunkOffThread = true;
      this.#chunk = $newPromise<void>();
      this.#stepOffThread(bytes, isLast);
      return this.#chunk;
    }
    try {
      switch (this.#stepHere(bytes, isLast)) {
        case Outcome.Done:
          return resolvedWith(undefined);
        case Outcome.DoneAndFull:
          return (this.whenSinkIsReady = $newPromise<void>());
        default:
          return (this.#chunk = $newPromise<void>());
      }
    } catch (error) {
      return rejectedWith(error);
    } finally {
      this.#releaseIfIdle();
    }
  }

  #isFull(isSinkFull: boolean): boolean {
    return this.sink === undefined ? this.transformStream.hasBackpressure : isSinkFull;
  }

  /** Hands output to the sink or to the reader. Returns whether the sink is full. */
  #give(output: unknown): boolean {
    if (this.sink !== undefined) return isSinkFull(this.writeToSink(this.sink, output));
    if (byteLengthOf(output) > 0) this.transformStream.controller.enqueue(output);
    return false;
  }

  /** Steps until the chunk ends or nobody takes more. */
  #stepHere(bytes: Bytes | undefined, isLast: boolean): Outcome {
    const isContinued = this.isPending;
    const more = this.#more;
    this.#isInUse = true;
    try {
      while (true) {
        const { sink } = this;
        more[0] = false;
        const output = native.step(this.#coder!, bytes, isLast, sink, more);
        const needsMore = more[0];
        const isFull = this.#isFull(sink === undefined ? this.#give(output) : isSinkFull(output));
        if (isContinued && !this.isPending) return Outcome.Pending;
        if (!needsMore) return isFull && this.sink !== undefined ? Outcome.DoneAndFull : Outcome.Done;
        if (isFull) return Outcome.Pending;
        bytes = undefined;
      }
    } finally {
      this.#isInUse = false;
    }
  }

  #stepOffThread(bytes: Bytes | undefined, isLast: boolean): void {
    this.#isStepOffThread = true;
    native.stepOffThread(this.#coder!, this, bytes, isLast);
  }

  /** The end of a step on the other thread. `output` is nothing if there is none. */
  delivered(output: unknown, needsMore: boolean, failure: { readonly error: unknown } | undefined): void {
    let isFull = false;
    if (failure === undefined && output !== undefined && this.isPending) {
      try {
        isFull = this.#give(output);
      } catch (error) {
        failure = { error };
      }
    }
    this.#isStepOffThread = false;
    if (!this.isPending) this.#releaseIfIdle();
    else if (failure !== undefined) this.#settle(failure);
    else if (!needsMore) this.#end(this.#isFull(isFull) && this.sink !== undefined);
    else if (!this.#isFull(isFull)) this.#stepOffThread(undefined, false);
  }

  resume(): void {
    if (this.#isStepOffThread) return;
    if (this.#isChunkOffThread) {
      this.#stepOffThread(undefined, false);
      return;
    }
    try {
      const outcome = this.#stepHere(undefined, false);
      if (outcome !== Outcome.Pending) this.#end(outcome === Outcome.DoneAndFull);
    } catch (error) {
      if (this.isPending) this.#settle({ error });
    }
    this.#releaseIfIdle();
  }

  #takeChunk(): Promise<void> | undefined {
    const chunk = this.#chunk;
    this.#chunk = undefined;
    this.#isChunkOffThread = false;
    this.#releaseIfIdle();
    return chunk;
  }

  #settle(failure?: { readonly error: unknown }): void {
    const chunk = this.#takeChunk()!;
    if (failure === undefined) $resolvePromise(chunk, undefined);
    else $rejectPromise(chunk, failure.error);
  }

  /** With a full sink the chunk ends when the sink has room again. */
  #end(isSinkFull: boolean): void {
    if (isSinkFull) this.whenSinkIsReady = this.#takeChunk();
    else this.#settle();
  }

  abandon(): void {
    if (!this.isPending) return;
    this.#isToBeReleased = true;
    this.#settle();
  }

  release(): void {
    this.#isToBeReleased = true;
    this.#releaseIfIdle();
  }

  #releaseIfIdle(): void {
    if (!this.#isToBeReleased || this.#isInUse || this.#isStepOffThread || this.isPending) return;
    this.#isToBeReleased = false;
    const coder = this.#coder;
    this.#coder = undefined;
    if (coder !== undefined) native.release(coder);
  }
}

/** A string is taken as UTF-8, as node:zlib does. */
function bytesOf(chunk: unknown): Bytes {
  if (typeof chunk === "string") return concatenate([chunk]);
  if (chunk === null) {
    const error = $ERR_STREAM_NULL_VALUES();
    error.message = "May not write null values to stream";
    throw error;
  }
  const buffer = isView(chunk) ? new ViewFacts(chunk).buffer : chunk;
  if (!isArrayBuffer(buffer) || isSharedBuffer(buffer)) throw wrongType("chunk", "BufferSource", chunk);
  if (isDetachedBuffer(buffer)) $throwTypeError("Cannot transform a detached buffer");
  return chunk as Bytes;
}

class TextEncoderCodec extends ByteCodec {
  /** The first half of a surrogate pair at the end of the last chunk, or an empty string. */
  #openPair = "";

  transform(chunk: unknown): Promise<unknown> {
    try {
      const text = this.#openPair + `${chunk as string}`;
      const whole = native.withoutOpenPair(text);
      this.#openPair = whole.length < text.length ? text[text.length - 1]! : "";
      return this.#give(whole);
    } catch (error) {
      return rejectedWith(error);
    }
  }

  flush(): Promise<unknown> {
    try {
      return this.#give(this.#openPair);
    } catch (error) {
      return rejectedWith(error);
    }
  }

  #give(text: string): Promise<unknown> {
    if (text.length === 0) return resolvedWith(undefined);
    if (this.sink === undefined) {
      this.transformStream.controller.enqueue(new Uint8Array(concatenate([text])));
    } else if (isSinkFull(this.writeToSink(this.sink, text))) {
      return (this.whenSinkIsReady = $newPromise<void>());
    }
    return resolvedWith(undefined);
  }

  get isPending(): boolean {
    return false;
  }

  resume(): void {}
  abandon(): void {}
  release(): void {}
}

const unfinished = { __proto__: null as any, stream: true };

class TextDecoderCodec implements TransformAlgorithms {
  readonly #decoder: TextDecoder;
  readonly encoding: string;
  readonly fatal: boolean;
  readonly ignoreBOM: boolean;

  constructor(label: string | undefined, fatal: boolean, ignoreBOM: boolean) {
    const { Decoder, getEncoding } = originalDecoding();
    this.#decoder = new Decoder(label as any, { __proto__: null as any, fatal, ignoreBOM });
    this.encoding = getEncoding.$call(this.#decoder);
    this.fatal = fatal;
    this.ignoreBOM = ignoreBOM;
  }

  transform(chunk: unknown, controller: TransformController): Promise<unknown> {
    try {
      const byteLength = byteLengthOf(chunk);
      if (byteLength < 0) throw wrongType("chunk", "BufferSource", chunk);
      if (byteLength > 0)
        this.#give(originalDecoding().decode.$call(this.#decoder, chunk as Bytes, unfinished), controller);
      return resolvedWith(undefined);
    } catch (error) {
      return rejectedWith(error);
    }
  }

  flush(controller: TransformController): Promise<unknown> {
    try {
      this.#give(originalDecoding().decode.$call(this.#decoder), controller);
      return resolvedWith(undefined);
    } catch (error) {
      return rejectedWith(error);
    }
  }

  #give(text: string, controller: TransformController): void {
    if (text.length > 0) controller.enqueue(text);
  }

  cancel(): Promise<unknown> {
    return resolvedWith(undefined);
  }
}

/** Their place is the number of the format in Rust. */
const formats = ["deflate", "deflate-raw", "gzip", "brotli", "zstd"];
const defaultHighWaterMark = 64 * 1024;

function toFormat(value: unknown): number {
  const name = `${value as string}`;
  for (let i = 0; i < formats.length; i++) if (formats[i] === name) return i;
  throw $ERR_INVALID_ARG_VALUE("format", value, "must be one of: deflate, deflate-raw, gzip, brotli, zstd");
}

function toHighWaterMark(strategy: unknown): number {
  return highWaterMarkOf(toStrategy(strategy, "The queuing strategy must be an object"), defaultHighWaterMark);
}

/** Bun's own option beside the queuing strategy. */
function toLevel(strategy: any, format: number): number | undefined {
  if (!$isObject(strategy)) return undefined;
  const { level: given } = strategy as any;
  if (given === undefined) return undefined;
  const level = +given;
  const name = formats[format]!;
  const min = name === "zstd" ? 1 : 0;
  const max = name === "zstd" ? 22 : name === "brotli" ? 11 : 9;
  if (!(level >= min && level <= max) || level !== trunc(level)) {
    $throwRangeError(`The compression level must be an integer between ${min} and ${max} for ${name}`);
  }
  return level;
}

/** Node checks `this` here, unlike in its other classes of web streams. */
function defineCodecStream<Internal extends { readonly transform: Transform }>(
  constructor: Function,
  brand: Brand<Internal>,
  prototype: { constructor: Function },
  ownFacts: (internal: Internal) => object,
): void {
  defineInterface(constructor, prototype, value => {
    const internal = brand.of(value);
    if (internal === undefined) throw $ERR_INVALID_THIS(constructor.name);
    const { readable, writable } = internal.transform;
    return { ...ownFacts(internal), readable: readable.facade, writable: writable.facade };
  });
}

interface Compression {
  readonly transform: Transform;
}

const compressionBrand: Brand<Compression> = createBrand();
const decompressionBrand: Brand<Compression> = createBrand();

const CompressionStream = constructorOf(
  {
    CompressionStream(this: Function | undefined, format: unknown) {
      if (this === undefined) throwCalledWithoutNew("CompressionStream");
      const number = toFormat(format);
      const strategy = arguments[1];
      const highWaterMark = toHighWaterMark(strategy);
      const coder = native.createCoder(number, false, highWaterMark, toLevel(strategy, number));
      if (coder === undefined) $throwTypeError("failed to initialize compressor");
      const object = createFrom(this, CompressionStream.prototype);
      compressionBrand.attach(object, { transform: new CompressionCodec(coder).attachTo(object) });
      return object;
    },
  }.CompressionStream,
);

const DecompressionStream = constructorOf(
  {
    DecompressionStream(this: Function | undefined, format: unknown) {
      if (this === undefined) throwCalledWithoutNew("DecompressionStream");
      const number = toFormat(format);
      const coder = native.createCoder(number, true, toHighWaterMark(arguments[1]), undefined);
      if (coder === undefined) $throwTypeError("failed to initialize decompressor");
      const object = createFrom(this, DecompressionStream.prototype);
      decompressionBrand.attach(object, { transform: new CompressionCodec(coder).attachTo(object) });
      return object;
    },
  }.DecompressionStream,
);

function toTransformOf(brand: Brand<Compression>, name: string): (value: unknown) => Transform {
  return value => {
    const internal = brand.of(value);
    if (internal === undefined) throw $ERR_INVALID_THIS(name);
    return internal.transform;
  };
}

const toCompression = toTransformOf(compressionBrand, "CompressionStream");

defineCodecStream(
  CompressionStream,
  compressionBrand,
  {
    constructor: CompressionStream,
    get readable(): object {
      return toCompression(this).readable.facade;
    },
    get writable(): object {
      return toCompression(this).writable.facade;
    },
  } as { constructor: Function },
  () => ({}),
);

const toDecompression = toTransformOf(decompressionBrand, "DecompressionStream");

defineCodecStream(
  DecompressionStream,
  decompressionBrand,
  {
    constructor: DecompressionStream,
    get readable(): object {
      return toDecompression(this).readable.facade;
    },
    get writable(): object {
      return toDecompression(this).writable.facade;
    },
  } as { constructor: Function },
  () => ({}),
);

const textEncoderBrand: Brand<Compression> = createBrand();

const TextEncoderStream = constructorOf(
  {
    TextEncoderStream(this: Function | undefined) {
      if (this === undefined) throwCalledWithoutNew("TextEncoderStream");
      const object = createFrom(this, TextEncoderStream.prototype);
      textEncoderBrand.attach(object, { transform: new TextEncoderCodec().attachTo(object) });
      return object;
    },
  }.TextEncoderStream,
);

const toEncoderTransform = toTransformOf(textEncoderBrand, "TextEncoderStream");

defineCodecStream(
  TextEncoderStream,
  textEncoderBrand,
  {
    constructor: TextEncoderStream,
    get encoding(): string {
      toEncoderTransform(this);
      return "utf-8";
    },
    get readable(): object {
      return toEncoderTransform(this).readable.facade;
    },
    get writable(): object {
      return toEncoderTransform(this).writable.facade;
    },
  } as { constructor: Function },
  () => ({ encoding: "utf-8" }),
);

interface Decoder extends Compression {
  readonly codec: TextDecoderCodec;
}

const textDecoderBrand: Brand<Decoder> = createBrand();

const TextDecoderStream = constructorOf(
  {
    TextDecoderStream(this: Function | undefined) {
      if (this === undefined) throwCalledWithoutNew("TextDecoderStream");
      const options = arguments[1];
      let fatal = false;
      let ignoreBOM = false;
      if (options != null) {
        if (!$isObject(options)) throw $ERR_INVALID_ARG_TYPE("options", "object", options);
        fatal = !!(options as any).fatal;
        ignoreBOM = !!(options as any).ignoreBOM;
      }
      const codec = new TextDecoderCodec(arguments[0], fatal, ignoreBOM);
      const object = createFrom(this, TextDecoderStream.prototype);
      textDecoderBrand.attach(object, { codec, transform: attachTransform(object, codec) });
      return object;
    },
  }.TextDecoderStream,
);

const toDecoderTransform = toTransformOf(textDecoderBrand, "TextDecoderStream");

/** For the facts about the decoder. The error is not the one of `readable` and `writable`. */
function toDecoder(value: unknown, member: string): TextDecoderCodec {
  const internal = textDecoderBrand.of(value);
  if (internal === undefined) {
    const error = $ERR_INVALID_THIS("TextDecoderStream");
    error.message = `Can only call TextDecoderStream.${member} on instances of TextDecoderStream`;
    throw error;
  }
  return internal.codec;
}

defineCodecStream(
  TextDecoderStream,
  textDecoderBrand,
  {
    constructor: TextDecoderStream,
    get encoding(): string {
      return toDecoder(this, "encoding").encoding;
    },
    get fatal(): boolean {
      return toDecoder(this, "fatal").fatal;
    },
    get ignoreBOM(): boolean {
      return toDecoder(this, "ignoreBOM").ignoreBOM;
    },
    get readable(): object {
      return toDecoderTransform(this).readable.facade;
    },
    get writable(): object {
      return toDecoderTransform(this).writable.facade;
    },
  } as { constructor: Function },
  ({ codec: { encoding, fatal, ignoreBOM } }) => ({ encoding, fatal, ignoreBOM }),
);

/** `Bun__CompressionStream__deliverAsync` of Rust. */
function delivered(codec: CompressionCodec, output: unknown, needsMore: boolean, hasFailed: boolean, error: unknown) {
  codec.delivered(output, needsMore, hasFailed ? { error } : undefined);
}

export default { CompressionStream, DecompressionStream, TextEncoderStream, TextDecoderStream, delivered };
