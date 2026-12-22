/** The consumers of a stream that JavaScript made: what they give, what they refuse and what is left of the stream. */
"use strict";

(async () => {
  const lines = [];
  const shown = value => {
    if (ArrayBuffer.isView(value) && value.buffer.detached) return "detached";
    if (value instanceof Uint8Array) return `Uint8Array(${value.join()})`;
    if (value instanceof ArrayBuffer) return `ArrayBuffer(${new Uint8Array(value).join()})`;
    if (Array.isArray(value)) return `[${value.map(shown).join(", ")}]`;
    if (value instanceof Error) return `${value.name} ${value.code} ${value.message}`;
    if (typeof value === "string") return `"${escape(value)}"`;
    return value && typeof value === "object" ? JSON.stringify(value) : String(value);
  };
  const outcome = async run => {
    let result;
    try {
      result = run();
    } catch (error) {
      return `threw ${shown(error)}`;
    }
    const kind = result instanceof Promise ? "" : "no promise ";
    try {
      return kind + shown(await result);
    } catch (error) {
      return `${kind}rejected ${shown(error)}`;
    }
  };
  const log = (...texts) => lines.push(texts.join(" "));
  const of = (chunks, isLate = false) =>
    new ReadableStream({
      async start(controller) {
        if (isLate) await 0;
        for (const chunk of chunks) controller.enqueue(chunk);
        controller.close();
      },
    });
  const pulled = chunks =>
    new ReadableStream(
      {
        pull(controller) {
          if (chunks.length === 0) controller.close();
          else controller.enqueue(chunks.shift());
        },
      },
      { highWaterMark: 0 },
    );
  const consumers = {
    text: stream => stream.text(),
    bytes: stream => stream.bytes(),
    json: stream => stream.json(),
    array: Bun.readableStreamToArray,
    arrayBuffer: Bun.readableStreamToArrayBuffer,
    blob: async stream => (await stream.blob()).text(),
  };

  const bytes = (...values) => new Uint8Array(values);
  const detached = () => {
    const view = bytes(1, 2);
    view.buffer.transfer();
    return view;
  };
  const chunkLists = {
    nothing: [],
    "an empty string": [""],
    "no bytes": [bytes()],
    "one string": ["a\u00e4\u20ac"],
    "one with a mark": ["\ufeffa"],
    "only a mark": ["\ufeff"],
    "one chunk": [bytes(104, 105)],
    "one chunk with a mark": [bytes(0xef, 0xbb, 0xbf, 105)],
    "two marks": [bytes(0xef, 0xbb, 0xbf, 0xef, 0xbb, 0xbf, 105)],
    "strings of both widths": ["\u00e9", "\u20ac", "z"],
    "a mark in the second string": ["a", "\ufeffb"],
    "a pair in two strings": ["\ud83d", "\ude00"],
    "a lone surrogate": ["a\ud83d"],
    "a lone surrogate with bytes": ["\ud83d", bytes(33)],
    "a pair in two strings with bytes": ["\ud83d", "\ude00", bytes(33)],
    "a sequence in two chunks": [bytes(0xe2, 0x82), bytes(0xac)],
    "broken bytes": [bytes(0xff, 65, 0xe2, 0x82), bytes(66)],
    mixed: ["a", bytes(98).buffer, new DataView(bytes(0, 99).buffer, 1), new Uint16Array([0x6564])],
    "an empty chunk between": ["a", bytes(), "", "b"],
    "an empty buffer in a pair": ["\ud83d", bytes(), "\ude00"],
    "empty buffers in a pair": ["\ud83d", bytes(), new ArrayBuffer(0), "\ude00"],
    "a detached buffer in a pair": ["\ud83d", detached(), "\ude00"],
    "an empty buffer in a pair before bytes": ["\ud83d", bytes(), "\ude00", bytes(33)],
    "an empty buffer after a lone surrogate": ["\ud83d", bytes()],
    json: ['{"a":', "[1,2]}"],
    "bytes of json": [bytes(91, 49), bytes(93)],
    "a mark before json": ["\ufeff[1]"],
  };
  for (const [name, chunks] of Object.entries(chunkLists)) {
    for (const [consumer, run] of Object.entries(consumers)) {
      const all = [() => of([...chunks]), () => of([...chunks], true), () => pulled([...chunks])];
      const results = [];
      for (const make of all) {
        const stream = make();
        const result = await outcome(() => run(stream));
        results.push(consumer === "json" ? result.replace(/SyntaxError.*/s, "SyntaxError") : result);
      }
      const isSame = results.every(result => result === results[0]);
      log(name, consumer, isSame ? results[0] : results.join(" | "));
    }
  }

  for (const chunk of [1, null, undefined, {}, [1], true]) {
    for (const consumer of ["text", "bytes", "array", "arrayBuffer"]) {
      log("not a chunk", shown(chunk), consumer, await outcome(() => consumers[consumer](of([chunk]))));
      log("not a chunk, second", shown(chunk), consumer, await outcome(() => consumers[consumer](of(["a", chunk]))));
    }
  }

  for (const [consumer, run] of Object.entries(consumers)) {
    const state = stream => `locked ${stream.locked} ${await0(stream)}`;
    const await0 = stream => ["readable", "errored", "disturbed"].map(it => stream[Symbol.for(`nodejs.stream.${it}`)]);

    const stream = of(["1"]);
    const result = run(stream);
    log(consumer, "at once", state(stream));
    await result;
    log(consumer, "afterwards", state(stream));
    log(consumer, "again", await outcome(() => run(stream)));

    const open = new ReadableStream();
    void run(open);
    log(consumer, "of an open stream", state(open), await outcome(() => run(open)));

    const locked = of(["1"]);
    const reader = locked.getReader();
    log(consumer, "of a locked stream", await outcome(() => run(locked)));
    await reader.read();
    reader.releaseLock();
    log(consumer, "of a disturbed stream", await outcome(() => run(locked)));

    const cancelled = of(["1"]);
    await cancelled.cancel();
    log(consumer, "of a cancelled stream", await outcome(() => run(cancelled)));

    const failed = new ReadableStream({ start: controller => controller.error(new RangeError("early")) });
    log(consumer, "of a failed stream", await outcome(() => run(failed)), state(failed));
    let count = 0;
    const failing = new ReadableStream({
      pull(controller) {
        if (count++) throw new RangeError("late");
        controller.enqueue("1");
      },
    });
    log(consumer, "of a failing stream", await outcome(() => run(failing)), state(failing));

    const branches = of(["1", "2"]).tee();
    log(consumer, "of both branches", await outcome(() => run(branches[0])), await outcome(() => run(branches[1])));
    const byteStream = new ReadableStream({
      type: "bytes",
      pull(controller) {
        controller.enqueue(bytes(49));
        controller.enqueue(bytes(50));
        controller.close();
      },
    });
    log(consumer, "of a byte stream", await outcome(() => run(byteStream)));
    log(consumer, "of from()", await outcome(() => run(ReadableStream.from(["1", "2"]))));
    log(consumer, "of a transform", await outcome(() => run(of(["1", "2"]).pipeThrough(new TransformStream()))));
  }

  const direct = chunks =>
    new ReadableStream({
      type: "direct",
      pull(controller) {
        for (const chunk of chunks) controller.write(chunk);
        controller.end();
      },
    });
  const started = chunks => {
    const stream = direct(chunks);
    stream.getReader().releaseLock();
    return stream;
  };
  const withThen = async (name, prototype, cases) => {
    for (const [consumer, chunks] of cases) {
      const streams = [of(chunks), of(chunks, true), pulled([...chunks]), direct(chunks), started(chunks)];
      prototype.then = function (resolve) {
        resolve(null);
      };
      for (const stream of streams) log("a thenable", name, consumer, await outcome(() => consumers[consumer](stream)));
      delete prototype.then;
    }
  };
  await withThen("array", Array.prototype, [
    ["text", ["a", "b"]],
    ["json", ["[1,", "2]"]],
    ["array", ["a"]],
    ["arrayBuffer", [bytes(1)]],
    ["bytes", [bytes(2)]],
    ["blob", ["a"]],
  ]);
  await withThen("buffer", ArrayBuffer.prototype, [["arrayBuffer", [bytes(1)]]]);
  await withThen("view", Uint8Array.prototype, [["bytes", [bytes(2)]]]);

  Object.defineProperty(Array.prototype, 0, { set() {}, configurable: true });
  const swallowed = await outcome(() => of(["a", "b", bytes(99)]).text());
  delete Array.prototype[0];
  log("a setter on arrays", swallowed);

  const pulls = [];
  const counted = new ReadableStream(
    {
      pull(controller) {
        pulls.push(controller.desiredSize);
        if (pulls.length > 5) controller.close();
        else for (let i = 0; i < pulls.length; i++) controller.enqueue(`${pulls.length}`);
      },
    },
    { highWaterMark: 3 },
  );
  log("pulls", await outcome(() => counted.text()), pulls.join());

  const order = [];
  const quick = of(["1"]);
  const text = quick.text().then(() => order.push("text"));
  let ticks = Promise.resolve();
  for (let i = 0; i < 8; i++) ticks = ticks.then(() => order.push(i));
  await Promise.all([text, ticks]);
  log("order", order.join());

  const received = [];
  for (const value of [undefined, 1, {}, "a"]) {
    for (const name of ["Text", "Array", "ArrayBuffer", "Bytes", "JSON", "Blob", "FormData"]) {
      received.push(await outcome(() => Bun[`readableStreamTo${name}`](value)));
    }
  }
  log("refused", new Set(received).size, received[0]);

  await new Promise(resolve => setTimeout(resolve, 1));
  for (const error of globalThis.takeUncaughtErrors?.() ?? []) log("uncaught", shown(error));
  console.log(lines.join("\n"));
})();
