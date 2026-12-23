/**
 * What a program and the streams find around them, as far as the tests of this folder need it: timers on a clock that
 * jumps, AbortController, DOMException, TextDecoder, Blob, ArrayBufferSink. It adds to the table that
 * ../builtins/standins.js made. `rust` has the functions of glue/streams_bun.c.
 */
(() => {
  "use strict";

  const timers = [];
  let now = 0;
  let lastTimer = 0;
  const addTimer = (callback, delay = 0, values, every) => {
    const id = ++lastTimer;
    timers.push({ id, at: now + Math.max(0, +delay || 0), callback, values, every });
    return id;
  };
  globalThis.setTimeout = (callback, delay, ...values) => addTimer(callback, delay, values);
  globalThis.setInterval = (callback, delay, ...values) => addTimer(callback, delay, values, delay);
  globalThis.clearTimeout = globalThis.clearInterval = id => {
    const index = timers.findIndex(timer => timer.id === id);
    if (index >= 0) timers.splice(index, 1);
  };
  globalThis.runNextTimer = () => {
    if (runTicks()) return true;
    if (timers.length === 0) return false;
    let next = timers[0];
    for (let i = 1; i < timers.length; i++) if (timers[i].at < next.at) next = timers[i];
    now = next.at;
    if (next.every === undefined) timers.splice(timers.indexOf(next), 1);
    else next.at = now + Math.max(1, next.every);
    next.callback(...next.values);
    return true;
  };
  globalThis.queueMicrotask ??= callback => void Promise.resolve().then(callback);
  globalThis.console = { log: print, warn: print, error: print };
  globalThis.Bun.gc = collectGarbage;
  globalThis.self = globalThis;

  const uncaught = [];
  globalThis.onUncaughtError = error => void uncaught.push(error);
  globalThis.takeUncaughtErrors = () => uncaught.splice(0);

  globalThis.DOMException = class DOMException extends Error {
    constructor(message = "", name = "Error") {
      super(message);
      Object.defineProperty(this, "name", { value: name, configurable: true });
    }
  };

  globalThis.structuredClone = (value, { transfer = [] } = {}) => {
    const isView = ArrayBuffer.isView(value);
    const buffer = isView ? value.buffer : value;
    if (transfer.length !== 1 || transfer[0] !== buffer) throw new Error("structuredClone has no stand-in for this");
    const { byteOffset, length } = value;
    const moved = buffer.transfer();
    return isView ? new value.constructor(moved, byteOffset, length) : moved;
  };

  const internals = new WeakMap();
  class EventTarget {
    #listeners = [];
    addEventListener(type, listener) {
      this.#listeners.push({ type, listener });
    }
    removeEventListener(type, listener) {
      this.#listeners = this.#listeners.filter(it => it.type !== type || it.listener !== listener);
    }
    dispatchEvent(event) {
      for (const { type, listener } of [...this.#listeners]) {
        if (type !== event.type) continue;
        try {
          listener.call(this, event);
        } catch (error) {
          onUncaughtError(error);
        }
      }
      return true;
    }
  }
  class AbortSignal extends EventTarget {
    onabort = null;
    get aborted() {
      return internals.get(this).aborted;
    }
    get reason() {
      return internals.get(this).reason;
    }
    static abort(reason) {
      const controller = new AbortController();
      controller.abort(reason);
      return controller.signal;
    }
  }
  const createSignal = () => {
    const signal = new AbortSignal();
    internals.set(signal, { aborted: false, reason: undefined, algorithms: new Map(), lastId: 0 });
    return signal;
  };
  class AbortController {
    #signal = createSignal();
    get signal() {
      return this.#signal;
    }
    abort(reason = new DOMException("The operation was aborted.", "AbortError")) {
      const state = internals.get(this.#signal);
      if (state.aborted) return;
      state.aborted = true;
      state.reason = reason;
      const algorithms = [...state.algorithms.values()];
      state.algorithms.clear();
      for (const algorithm of algorithms) algorithm(reason);
      const event = { type: "abort", target: this.#signal };
      this.#signal.onabort?.(event);
      this.#signal.dispatchEvent(event);
    }
  }
  const { abort } = AbortController.prototype;
  const signalOf = Object.getOwnPropertyDescriptor(AbortController.prototype, "signal").get;
  Object.assign(globalThis, { EventTarget, AbortSignal, AbortController });

  const messages = {
    ERR_INVALID_STATE: text => `Invalid state: ${text}`,
    ERR_INVALID_THIS: name => `Value of "this" must be of type ${name}`,
    ERR_ILLEGAL_CONSTRUCTOR: () => "Illegal constructor",
    ERR_INVALID_ARG_VALUE: (name, value, reason = "is invalid") => {
      const what = name.includes(".") ? "property" : "argument";
      return `The ${what} '${name}' ${reason}. Received ${load("internal:util/inspect").inspect(value)}`;
    },
  };
  const makeErrorWithCode = standins.jsFunctionMakeErrorWithCode;
  Object.assign(standins, {
    jsFunctionMakeErrorWithCode(number, ...values) {
      const [code] = errorCodes[number];
      const error = makeErrorWithCode(number, ...values);
      if (Object.hasOwn(messages, code)) {
        Object.defineProperty(error, "message", {
          value: messages[code](...values),
          writable: true,
          configurable: true,
        });
      }
      return error;
    },
    js2native_bindgen_TextObject_stringWidth: text => text.length,
    inspectValue(value) {
      if (typeof value === "function") return value.name ? `[Function: ${value.name}]` : "[Function (anonymous)]";
      if (typeof value !== "object" || value === null) return String(value);
      return load("internal:util/inspect").inspect(value, { breakLength: Infinity, depth: Infinity, compact: true });
    },
    isAbortSignal: value => internals.has(value),
    isAborted: signal => internals.get(signal).aborted,
    abortReason: signal => internals.get(signal).reason,
    addAbortAlgorithm(signal, algorithm) {
      const state = internals.get(signal);
      state.algorithms.set(++state.lastId, algorithm);
      return state.lastId;
    },
    removeAbortAlgorithm: (signal, id) => void internals.get(signal).algorithms.delete(id),
    createForStream: () => new AbortController(),
    abortForStream: (controller, reason) => abort.call(controller, reason),
    signal: controller => signalOf.call(controller),
    nextTick: (callback, value) => process.nextTick(callback, value),
    finishBlobOfStream: (blob, type, facts) => void Object.assign(blob, { type, facts }),
  });

  const bytesOf = chunk => {
    if (typeof chunk === "string")
      return Uint8Array.from(unescape(encodeURIComponent(chunk.toWellFormed())), c => c.charCodeAt());
    if (ArrayBuffer.isView(chunk)) {
      return chunk.buffer.detached
        ? new Uint8Array(0)
        : new Uint8Array(chunk.buffer, chunk.byteOffset, chunk.byteLength);
    }
    if (chunk instanceof ArrayBuffer) return new Uint8Array(chunk);
    throw Object.assign(new TypeError("write() expects a string, ArrayBufferView, or ArrayBuffer"), {
      code: chunk == null ? "ERR_STREAM_NULL_VALUES" : "ERR_INVALID_ARG_TYPE",
    });
  };
  const joined = chunks => {
    const all = new Uint8Array(chunks.reduce((sum, { length }) => sum + length, 0));
    let at = 0;
    for (const chunk of chunks) {
      all.set(chunk, at);
      at += chunk.length;
    }
    return all;
  };
  natives.Blob = globalThis.Blob = class Blob {
    #bytes;
    constructor(parts) {
      this.#bytes = joined((parts ?? []).map(part => (part instanceof Blob ? part.#bytes : bytesOf(part)).slice()));
    }
    get size() {
      return this.#bytes.length;
    }
    async text() {
      return new natives.TextDecoder().decode(this.#bytes);
    }
  };
  natives.FormData = class FormData {
    static from(blob, contentType) {
      return { blob, contentType };
    }
  };
  standins.ArrayBufferSink = class ArrayBufferSink {
    #chunks = [];
    #asUint8Array = false;
    start(options) {
      this.#asUint8Array = options.asUint8Array;
    }
    write(chunk) {
      const bytes = bytesOf(chunk).slice();
      this.#chunks.push(bytes);
      return bytes.length;
    }
    end() {
      const all = joined(this.#chunks);
      return this.#asUint8Array ? all : all.buffer;
    }
  };
  for (const name of Object.keys(rust)) if (name.startsWith("readableStreamTo")) Bun[name] = rust[name];
  /** The body that a Response makes of an async iterable. */
  globalThis.bodyOf = iterable => rust.tagged(iterable)[1];

  /** The UTF-8 decoder of the Encoding standard, one byte at a time. */
  natives.TextDecoder = class TextDecoder {
    #needed = 0;
    #seen = 0;
    #codePoint = 0;
    #lower = 0x80;
    #upper = 0xbf;
    #isFirst = true;
    #fatal;
    #ignoreBOM;
    constructor(label = "utf-8", { fatal = false, ignoreBOM = false } = {}) {
      if (!/^(utf-?8|unicode-1-1-utf-8)$/i.test(`${label}`.trim())) {
        const error = new RangeError(`Unsupported encoding label "${label}"`);
        throw Object.assign(error, { code: "ERR_ENCODING_NOT_SUPPORTED" });
      }
      this.#fatal = fatal;
      this.#ignoreBOM = ignoreBOM;
    }
    get encoding() {
      return "utf-8";
    }
    #reset() {
      this.#needed = this.#seen = this.#codePoint = 0;
      this.#lower = 0x80;
      this.#upper = 0xbf;
    }
    decode(input, { stream = false } = {}) {
      const bytes =
        input === undefined
          ? []
          : ArrayBuffer.isView(input)
            ? new Uint8Array(input.buffer, input.byteOffset, input.byteLength)
            : new Uint8Array(input);
      let text = "";
      const emit = codePoint => {
        if (!this.#isFirst || this.#ignoreBOM || codePoint !== 0xfeff) text += String.fromCodePoint(codePoint);
        this.#isFirst = false;
      };
      const replace = () => {
        if (!this.#fatal) return emit(0xfffd);
        const error = new TypeError("The encoded data was not valid for encoding utf-8");
        throw Object.assign(error, { code: "ERR_ENCODING_INVALID_ENCODED_DATA" });
      };
      for (let i = 0; i < bytes.length; i++) {
        const byte = bytes[i];
        if (this.#needed === 0) {
          if (byte < 0x80) emit(byte);
          else if (byte >= 0xc2 && byte <= 0xdf) [this.#needed, this.#codePoint] = [1, byte & 0x1f];
          else if (byte >= 0xe0 && byte <= 0xef) {
            if (byte === 0xe0) this.#lower = 0xa0;
            if (byte === 0xed) this.#upper = 0x9f;
            [this.#needed, this.#codePoint] = [2, byte & 0xf];
          } else if (byte >= 0xf0 && byte <= 0xf4) {
            if (byte === 0xf0) this.#lower = 0x90;
            if (byte === 0xf4) this.#upper = 0x8f;
            [this.#needed, this.#codePoint] = [3, byte & 7];
          } else replace();
        } else if (byte < this.#lower || byte > this.#upper) {
          this.#reset();
          replace();
          i--;
        } else {
          [this.#lower, this.#upper] = [0x80, 0xbf];
          this.#codePoint = (this.#codePoint << 6) | (byte & 0x3f);
          if (++this.#seen === this.#needed) {
            const codePoint = this.#codePoint;
            this.#reset();
            emit(codePoint);
          }
        }
      }
      if (!stream) {
        if (this.#needed > 0) replace();
        this.#reset();
        this.#isFirst = true;
      }
      return text;
    }
  };
  globalThis.TextDecoder = natives.TextDecoder;
  const { prototype } = natives.TextDecoder;
  const members = { decode: prototype.decode, encoding: Object.getOwnPropertyDescriptor(prototype, "encoding").get };
  standins.getTextDecoderConstructor = natives.TextDecoder;
  standins.jsBindgenClassMember = (instance, name) => members[name];
})();
