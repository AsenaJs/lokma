/** TransformStream and its controller. */
import type { SourceAlgorithms } from "./readable";
import type { Brand, Strategy } from "./shared";
import type { SinkAlgorithms } from "./writable";

const {
  native,
  resolvedWith,
  rejectedWith,
  chain,
  callbackMember,
  callStart,
  toStrategy,
  highWaterMarkOf,
  createBrand,
  defineMember,
  defineInterface,
  throwCalledWithoutNew,
  throwIllegalConstructor,
  constructorOf,
  createFrom,
} = require("internal/webstreams/shared") as typeof import("./shared").default;
const readables = require("internal/webstreams/readable") as typeof import("./readable").default;
const writables = require("internal/webstreams/writable") as typeof import("./writable").default;

const { react } = native;
const { create } = Object;

type Readable = InstanceType<typeof readables.Readable>;
type Writable = InstanceType<typeof writables.Writable>;
type ReadableController = InstanceType<typeof readables.DefaultController>;

/** [[transformAlgorithm]], [[flushAlgorithm]] and [[cancelAlgorithm]] of a controller. */
export interface TransformAlgorithms {
  transform(chunk: unknown, controller: TransformController): Promise<unknown>;
  flush(controller: TransformController): Promise<unknown>;
  cancel(reason: unknown): Promise<unknown>;
}

/** A native codec behind a transform stream. One chunk can take it many steps. */
export interface Codec {
  /** The rest of a chunk waits until the one who reads asks for it with `resume`. */
  readonly isPending: boolean;
  resume(): void;
  /** Nobody takes the rest of the chunk. */
  abandon(): void;
  /** No chunk comes any more. */
  release(): void;
  /** A native sink can take the output without the readable side. */
  readonly hasSink: boolean;
  attachSink(sink: object, write: (sink: object, chunk: unknown) => unknown): void;
  detachSink(): void;
  sinkReady(): void;
}

/** Without a transformer, and for a transformer without `transform`: the chunk goes on as it is. */
function passOn(chunk: unknown, controller: TransformController): Promise<unknown> {
  try {
    controller.enqueue(chunk);
    return resolvedWith(undefined);
  } catch (error) {
    return rejectedWith(error);
  }
}

const identity: TransformAlgorithms = {
  transform: passOn,
  flush: () => resolvedWith(undefined),
  cancel: () => resolvedWith(undefined),
};

/** The transformer that a program gave to the constructor. */
class ScriptTransformer implements TransformAlgorithms {
  readonly #transformer: unknown;
  readonly #transform: Function | undefined;
  readonly #flush: Function | undefined;
  readonly #cancel: Function | undefined;

  constructor({ object, transform, flush, cancel }: Transformer) {
    this.#transformer = object;
    this.#transform = transform;
    this.#flush = flush;
    this.#cancel = cancel;
  }

  transform(chunk: unknown, controller: TransformController): Promise<unknown> {
    if (this.#transform === undefined) return passOn(chunk, controller);
    try {
      return resolvedWith(this.#transform.$call(this.#transformer, chunk, controller.facade));
    } catch (error) {
      return rejectedWith(error);
    }
  }

  flush(controller: TransformController): Promise<unknown> {
    if (this.#flush === undefined) return resolvedWith(undefined);
    try {
      return resolvedWith(this.#flush.$call(this.#transformer, controller.facade));
    } catch (error) {
      return rejectedWith(error);
    }
  }

  cancel(reason: unknown): Promise<unknown> {
    if (this.#cancel === undefined) return resolvedWith(undefined);
    try {
      return resolvedWith(this.#cancel.$call(this.#transformer, reason));
    } catch (error) {
      return rejectedWith(error);
    }
  }
}

/** The internal part of a TransformStream. */
class Transform {
  readonly readable: Readable;
  readonly writable: Writable;
  readonly controller: TransformController;
  hasBackpressure = false;
  /** Only a stream with a native codec has it. */
  declare codec: Codec | undefined;
  static {
    defineMember(this.prototype, "codec", undefined);
  }
  #backpressureChange: Promise<void> | undefined = undefined;

  /** InitializeTransformStream and SetUpTransformStreamDefaultController. Both sides wait for `started`. */
  constructor(
    facade: object,
    algorithms: TransformAlgorithms,
    started: Promise<unknown>,
    writableHighWaterMark: number,
    writableSize: Strategy["size"],
    readableHighWaterMark: number,
    readableSize: Strategy["size"],
  ) {
    transformBrand.attach(facade, this);
    this.facade = facade;
    this.writable = writables.createStream(new TransformSink(this), started, writableHighWaterMark, writableSize);
    this.readable = readables.createStream(new TransformSource(this), started, readableHighWaterMark, readableSize);
    this.setBackpressure(true);
    this.controller = new TransformController(this, algorithms);
  }

  readonly facade: object;

  /** [[backpressureChangePromise]] */
  get backpressureChange(): Promise<void> {
    return this.#backpressureChange!;
  }

  /** The readable side has no controller any more once native code has read it to its end. */
  get readableController(): ReadableController | undefined {
    return this.readable.controller as ReadableController | undefined;
  }

  /** TransformStreamSetBackpressure */
  setBackpressure(hasBackpressure: boolean): void {
    if (this.#backpressureChange !== undefined) $resolvePromise(this.#backpressureChange, undefined);
    this.#backpressureChange = $newPromise<void>();
    this.hasBackpressure = hasBackpressure;
  }

  /** TransformStreamError */
  error(reason: unknown): void {
    this.readableController?.error(reason);
    this.errorWritable(reason);
  }

  /** TransformStreamErrorWritableAndUnblockWrite */
  errorWritable(reason: unknown): void {
    this.controller.clearAlgorithms();
    this.writable.controller.errorIfNeeded(reason);
    this.unblockWrite();
  }

  /** TransformStreamUnblockWrite */
  unblockWrite(): void {
    if (this.hasBackpressure) this.setBackpressure(false);
  }
}

/** The internal part of a TransformStreamDefaultController. */
class TransformController {
  readonly stream: Transform;
  algorithms: TransformAlgorithms;
  /** [[finishPromise]]: `flush` or `cancel` has been called, and nothing else will be. */
  finishPromise: Promise<void> | undefined = undefined;
  #facade: object | undefined = undefined;

  constructor(stream: Transform, algorithms: TransformAlgorithms) {
    this.stream = stream;
    this.algorithms = algorithms;
  }

  get facade(): object {
    let facade = this.#facade;
    if (facade === undefined) {
      facade = this.#facade = create(controllerPrototype) as object;
      controllerBrand.attach(facade, this);
    }
    return facade;
  }

  get desiredSize(): number | null {
    return this.stream.readableController?.desiredSize ?? null;
  }

  /** TransformStreamDefaultControllerClearAlgorithms */
  clearAlgorithms(): void {
    this.stream.codec?.release();
    this.algorithms = identity;
  }

  /** TransformStreamDefaultControllerEnqueue */
  enqueue(chunk: unknown): void {
    const { stream } = this;
    const { readableController } = stream;
    if (readableController === undefined || !readableController.canCloseOrEnqueue) {
      $throwTypeError(
        "Cannot enqueue a chunk into a TransformStream whose readable side is closed or has already requested close",
      );
    }
    try {
      readableController.enqueue(chunk);
    } catch (error) {
      stream.errorWritable(error);
      throw stream.readable.storedError;
    }
    const hasBackpressure = !readableController.shouldPull;
    if (hasBackpressure !== stream.hasBackpressure) stream.setBackpressure(true);
  }

  /** TransformStreamDefaultControllerPerformTransform */
  performTransform(chunk: unknown): Promise<unknown> {
    return chain(
      this.algorithms.transform(chunk, this),
      value => value,
      reason => {
        this.stream.error(reason);
        throw reason;
      },
    );
  }

  /** TransformStreamDefaultControllerTerminate */
  terminate(): void {
    this.stream.readableController?.close();
    this.stream.errorWritable($makeTypeError("The TransformStream has been terminated"));
  }

  /** Calls `flush` or `cancel` and gives [[finishPromise]]. If `otherSide` has failed by then, its error is the result. */
  finish(
    end: (algorithms: TransformAlgorithms) => Promise<unknown>,
    otherSide: { readonly state: string; readonly storedError: unknown },
    didEnd: () => void,
    didFail: (reason: unknown) => void,
  ): Promise<void> {
    if (this.finishPromise !== undefined) return this.finishPromise;
    const finished = (this.finishPromise = $newPromise<void>());
    const ended = end(this.algorithms);
    this.clearAlgorithms();
    react(
      ended,
      () => {
        if (otherSide.state === "errored") {
          $rejectPromise(finished, otherSide.storedError);
          return;
        }
        didEnd();
        $resolvePromise(finished, undefined);
      },
      reason => {
        didFail(reason);
        $rejectPromise(finished, reason);
      },
    );
    return finished;
  }
}

/** What the writable side writes to. */
class TransformSink implements SinkAlgorithms {
  readonly #stream: Transform;

  constructor(stream: Transform) {
    this.#stream = stream;
  }

  /** TransformStreamDefaultSinkWriteAlgorithm */
  write(chunk: unknown): Promise<unknown> {
    const stream = this.#stream;
    if (!stream.hasBackpressure) return stream.controller.performTransform(chunk);
    return chain(stream.backpressureChange, () => {
      const { state, storedError } = stream.writable;
      if (state === "erroring") throw storedError;
      return stream.controller.performTransform(chunk);
    });
  }

  /** TransformStreamDefaultSinkAbortAlgorithm */
  abort(reason: unknown): Promise<unknown> {
    const stream = this.#stream;
    return stream.controller.finish(
      algorithms => algorithms.cancel(reason),
      stream.readable,
      () => stream.readableController?.error(reason),
      error => stream.readableController?.error(error),
    );
  }

  /** TransformStreamDefaultSinkCloseAlgorithm */
  close(): Promise<unknown> {
    const stream = this.#stream;
    const { controller } = stream;
    return controller.finish(
      algorithms => algorithms.flush(controller),
      stream.readable,
      () => stream.readableController?.close(),
      error => stream.readableController?.error(error),
    );
  }
}

/** What the readable side reads from. */
class TransformSource implements SourceAlgorithms {
  readonly #stream: Transform;
  declare readonly linksAnotherStream: false;
  static {
    defineMember(this.prototype, "linksAnotherStream", false);
  }

  constructor(stream: Transform) {
    this.#stream = stream;
  }

  /** TransformStreamDefaultSourcePullAlgorithm */
  pull(): Promise<unknown> | undefined {
    const stream = this.#stream;
    stream.setBackpressure(false);
    if (stream.codec?.isPending) {
      stream.codec.resume();
      if (stream.hasBackpressure) return undefined;
    }
    return stream.backpressureChange;
  }

  /** TransformStreamDefaultSourceCancelAlgorithm */
  cancel(reason: unknown): Promise<unknown> {
    const stream = this.#stream;
    const { controller, writable } = stream;
    stream.codec?.abandon();
    const errorWritable = (error: unknown) => {
      writable.controller.errorIfNeeded(error);
      stream.unblockWrite();
    };
    return controller.finish(
      algorithms => algorithms.cancel(reason),
      writable,
      () => errorWritable(reason),
      errorWritable,
    );
  }
}

/** Of every TransformStream and every codec stream: what `$inheritsTransformStream` asks for. */
const transformBrand: Brand<Transform> = createBrand();
/** Of what the constructor TransformStream has made: the only streams that its getters accept. */
const interfaceBrand: Brand<Transform> = createBrand();
const controllerBrand: Brand<TransformController> = createBrand();

interface Transformer {
  readonly object: any;
  readonly cancel: Function | undefined;
  readonly flush: Function | undefined;
  readonly start: Function | undefined;
  readonly transform: Function | undefined;
}

/** Converts a Transformer, in the order of the alphabet. */
function toTransformer(transformer: any): Transformer {
  const owner = "transformer";
  const cancel = callbackMember(transformer, "cancel", owner);
  const flush = callbackMember(transformer, "flush", owner);
  const { readableType } = transformer;
  const start = callbackMember(transformer, "start", owner);
  const transform = callbackMember(transformer, "transform", owner);
  const { writableType } = transformer;
  if (readableType !== undefined) {
    $throwRangeError("The transformer's 'readableType' property is reserved and must not be present");
  }
  if (writableType !== undefined) {
    $throwRangeError("The transformer's 'writableType' property is reserved and must not be present");
  }
  return { object: transformer, cancel, flush, start, transform };
}

const TransformStream = constructorOf(function TransformStream(
  this: Function | undefined,
  transformer: any = undefined,
  writableStrategy: any = undefined,
  readableStrategy: any = undefined,
) {
  if (this === undefined) throwCalledWithoutNew("TransformStream");
  if (transformer !== undefined && !$isObject(transformer)) {
    $throwTypeError("TransformStream constructor takes an object as first argument");
  }
  const notAnObject = "The queuing strategy must be an object";
  const forWritable = toStrategy(writableStrategy, notAnObject);
  const forReadable = toStrategy(readableStrategy, notAnObject);
  const object = createFrom(this, transformStreamPrototype);
  const converted = transformer === undefined ? undefined : toTransformer(transformer);
  const readableHighWaterMark = highWaterMarkOf(forReadable, 0);
  const writableHighWaterMark = highWaterMarkOf(forWritable, 1);
  const started = $newPromise();
  const stream = new Transform(
    object,
    converted === undefined ? identity : new ScriptTransformer(converted),
    started,
    writableHighWaterMark,
    forWritable.size,
    readableHighWaterMark,
    forReadable.size,
  );
  interfaceBrand.attach(object, stream);
  $resolvePromise(started, callStart(converted, stream.controller));
  return object;
});

function toTransform(value: unknown): Transform {
  const stream = interfaceBrand.of(value);
  if (stream === undefined) throw $ERR_INVALID_THIS("TransformStream");
  return stream;
}

const transformStreamPrototype = {
  constructor: TransformStream,
  get readable(): object {
    return toTransform(this).readable.facade;
  },
  get writable(): object {
    return toTransform(this).writable.facade;
  },
};

defineInterface(TransformStream, transformStreamPrototype, value => {
  const stream = transformBrand.of(value);
  return (
    stream && {
      readable: stream.readable.facade,
      writable: stream.writable.facade,
      backpressure: stream.hasBackpressure,
    }
  );
});

function TransformStreamDefaultController() {
  throwIllegalConstructor();
}

function toController(value: unknown): TransformController {
  const controller = controllerBrand.of(value);
  if (controller === undefined) throw $ERR_INVALID_THIS("TransformStreamDefaultController");
  return controller;
}

const controllerPrototype = {
  constructor: TransformStreamDefaultController,
  get desiredSize(): number | null {
    return toController(this).desiredSize;
  },
  enqueue(chunk: unknown = undefined): void {
    toController(this).enqueue(chunk);
  },
  error(reason: unknown = undefined): void {
    toController(this).stream.error(reason);
  },
  terminate(): void {
    toController(this).terminate();
  },
};

defineInterface(TransformStreamDefaultController, controllerPrototype, value => {
  const controller = controllerBrand.of(value);
  return controller && { stream: controller.stream.facade };
});

export default {
  TransformStream,
  TransformStreamDefaultController,
  Transform,
  TransformController,
  transformBrand,
  identity,
};
