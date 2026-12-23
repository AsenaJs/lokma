/** What a program sees of the four codec streams. The bytes that a compressor makes are not looked at. */
"use strict";

(async () => {
  const { inspect } = globalThis.load ? load("internal:util/inspect") : require("node:util");
  const lines = [];
  const log = (...texts) => lines.push(texts.join(" "));
  const shown = value => {
    if (value instanceof Uint8Array) return `<${value.join()}>`;
    if (value instanceof Error) return `${value.name} ${value.code} ${value.message}`;
    if (Array.isArray(value)) return `[${value.map(shown).join(", ")}]`;
    return typeof value === "string" ? `"${escape(value)}"` : String(value);
  };
  const outcome = async run => {
    try {
      return shown(await run());
    } catch (error) {
      return `failed ${shown(error)}`;
    }
  };
  const through = async (stream, chunks) => {
    const writer = stream.writable.getWriter();
    const written = Promise.all([...chunks.map(chunk => writer.write(chunk)), writer.close()]);
    written.catch(() => {});
    const received = [];
    for await (const chunk of stream.readable) received.push(chunk);
    await written;
    return received;
  };
  const joined = chunks => new Uint8Array(chunks.flatMap(chunk => [...chunk]));
  const bytes = (...values) => new Uint8Array(values);
  const classes = { CompressionStream, DecompressionStream, TextEncoderStream, TextDecoderStream };
  const create = name => new classes[name](name.startsWith("Text") ? undefined : "gzip");

  for (const [name, constructor] of Object.entries(classes)) {
    log(name, constructor.name, constructor.length, Object.getOwnPropertyNames(constructor).sort().join());
    const { prototype } = constructor;
    for (const key of Reflect.ownKeys(prototype)) {
      const { value, get, set, ...flags } = Object.getOwnPropertyDescriptor(prototype, key);
      const kind = get
        ? `get ${get.name} ${get.length} ${set}`
        : `${typeof value} ${value.name ?? value} ${value.length}`;
      log(name, String(key), kind, JSON.stringify(flags));
      if (get) log(name, "of another object:", await outcome(() => get.call({})));
      if (get) log(name, "of a TransformStream:", await outcome(() => get.call(new TransformStream())));
    }
    log(name, "without new:", await outcome(() => constructor("gzip")));
    const stream = create(name);
    log(name, inspect(stream, { depth: 0 }), Object.prototype.toString.call(stream), stream instanceof TransformStream);
    log(name, "inspected elsewhere:", await outcome(() => inspect(Object.create(prototype))));
    log(name, stream.readable === stream.readable, stream.readable instanceof ReadableStream);
    log(name, stream.writable instanceof WritableStream, stream.writable.getWriter().desiredSize);
    const subclass = new (class extends constructor {})(name.startsWith("Text") ? undefined : "gzip");
    log(name, "subclass", subclass instanceof constructor, subclass.readable.locked);
    const writer = create(name).writable.getWriter();
    log(
      name,
      "a write without a reader:",
      await outcome(() => writer.write(name === "TextEncoderStream" ? "" : bytes())),
    );
    const cancelled = create(name);
    await cancelled.readable.cancel("why");
    log(name, "cancelled:", await outcome(() => cancelled.writable.getWriter().write("a")));
    const aborted = create(name);
    await aborted.writable.abort(new RangeError("why"));
    log(name, "aborted:", await outcome(() => aborted.readable.getReader().read()));
  }

  const texts = [
    ["a", "\u00e4\u20ac", ""],
    ["\ud83d", "\ude00"],
    ["\ud83d", "", "\ude00a"],
    ["\ud83d", "\ud83d\ude00"],
    ["\ud83d", "a"],
    ["a\ud83d"],
    ["\ude00\ud83d"],
    ["\ufeffa"],
    [1, null, undefined, { toString: () => "object" }, [2, 3]],
  ];
  for (const chunks of texts) {
    log("encode", shown(chunks.map(String)), await outcome(() => through(new TextEncoderStream(), chunks)));
  }
  const thrower = {
    toString: () => {
      throw new RangeError("in toString");
    },
  };
  log("encode", "a throw", await outcome(() => through(new TextEncoderStream(), ["a", thrower])));

  const encoded = [
    [bytes(97), bytes(0xe2, 0x82), bytes(0xac, 98)],
    [bytes(0xef), bytes(0xbb, 0xbf, 97)],
    [bytes(0xef, 0xbb, 0xbf), bytes(0xef, 0xbb, 0xbf)],
    [bytes(0xff, 97)],
    [bytes(0xe2, 0x82)],
    [bytes(), new ArrayBuffer(1), new DataView(bytes(97, 98).buffer, 1), new Uint16Array([0x6261])],
    [new Uint8Array(new SharedArrayBuffer(2))],
    [new SharedArrayBuffer(1)],
  ];
  for (const options of [undefined, { fatal: true }, { ignoreBOM: true }, { fatal: 1, ignoreBOM: 1 }]) {
    for (const [i, chunks] of encoded.entries()) {
      log(
        "decode",
        JSON.stringify(options),
        i,
        await outcome(() => through(new TextDecoderStream("utf-8", options), chunks)),
      );
    }
    const { encoding, fatal, ignoreBOM } = new TextDecoderStream(undefined, options);
    log("decoder", encoding, fatal, ignoreBOM);
  }
  const detached = bytes(97);
  detached.buffer.transfer();
  log("decode", "detached", await outcome(() => through(new TextDecoderStream(), [detached])));
  for (const chunk of ["text", 1, null, undefined, {}, [1]]) {
    log("decode", "wrong", await outcome(() => through(new TextDecoderStream(), [chunk])));
  }
  for (const label of ["UTF8", " utf-8 ", "nonsense", "", null, 5]) {
    log("label", String(label), await outcome(() => new TextDecoderStream(label).encoding));
  }
  for (const options of [null, 1, "a", true, {}, []]) {
    log("options", String(options), await outcome(() => new TextDecoderStream("utf-8", options).fatal));
  }

  for (const format of ["deflate", "deflate-raw", "gzip", "brotli", "zstd"]) {
    const compressed = await through(new CompressionStream(format), [bytes(1, 2), new Uint8Array(1000), "text"]);
    const restored = await through(new DecompressionStream(format), compressed);
    log(format, joined(restored).length, shown(joined(restored).slice(-5)));
    for (const level of [-1, 0, 1, 1.5, 9, 10, 11, 12, 22, 23, NaN, "3", null, {}]) {
      log(format, "level", String(level), await outcome(() => typeof new CompressionStream(format, { level })));
      if (level === 23) log(format, "no level", typeof new DecompressionStream(format, { level }));
    }
  }
  for (const format of ["GZIP", "", undefined, null, 1, {}, "br"]) {
    log("format", await outcome(() => new CompressionStream(format)));
    log("format", await outcome(() => new DecompressionStream(format)));
  }
  for (const strategy of [null, 1, "a", {}, { highWaterMark: 0 }, { highWaterMark: Infinity }]) {
    log("strategy", await outcome(() => typeof new CompressionStream("gzip", strategy)));
  }
  for (const strategy of [{ highWaterMark: -1 }, { highWaterMark: NaN }, { size: 1 }, { highWaterMark: "a" }]) {
    log("strategy", await outcome(() => new DecompressionStream("gzip", strategy)));
  }
  {
    const reads = [];
    const names = ["size", "level", "highWaterMark"];
    const get = name => ({ get: () => void reads.push(name) });
    const strategy = Object.defineProperties({}, Object.fromEntries(names.map(name => [name, get(name)])));
    const format = { toString: () => (reads.push("format"), "gzip") };
    new CompressionStream(format, strategy);
    new DecompressionStream(format, strategy);
    const options = { fatal: get("fatal"), ignoreBOM: get("ignoreBOM") };
    new TextDecoderStream({ toString: () => (reads.push("label"), "utf-8") }, Object.defineProperties({}, options));
    log("reads", reads.join());
  }
  const gone = bytes(1);
  gone.buffer.transfer();
  const wrong = [
    null,
    undefined,
    1,
    {},
    [1],
    gone,
    gone.buffer,
    new Uint8Array(new SharedArrayBuffer(1)),
    new SharedArrayBuffer(1),
  ];
  for (const chunk of wrong) {
    log("compress", "wrong", await outcome(() => through(new CompressionStream("gzip"), [chunk])));
    log("decompress", "wrong", await outcome(() => through(new DecompressionStream("gzip"), [chunk])));
  }
  {
    const source = new ReadableStream({
      start(controller) {
        controller.enqueue("gr\u00fc\u00dfe ");
        controller.enqueue("\ud83d");
        controller.enqueue("\ude00");
        controller.close();
      },
    });
    const text = source
      .pipeThrough(new TextEncoderStream())
      .pipeThrough(new CompressionStream("gzip"))
      .pipeThrough(new DecompressionStream("gzip"))
      .pipeThrough(new TextDecoderStream())
      .text();
    log("all four", shown(await text));
  }

  for (const side of ["readable", "writable"]) {
    const get = Object.getOwnPropertyDescriptor(TransformStream.prototype, side).get;
    for (const stream of [
      new CompressionStream("gzip"),
      new DecompressionStream("gzip"),
      new TextEncoderStream(),
      new TextDecoderStream(),
    ]) {
      log("getter of TransformStream", side, stream.constructor.name, await outcome(() => get.call(stream)));
    }
  }

  await new Promise(resolve => setTimeout(resolve, 1));
  for (const error of globalThis.takeUncaughtErrors?.() ?? []) log("uncaught", shown(error));
  console.log(lines.join("\n"));
})();
