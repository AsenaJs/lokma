/** Streams with `type: "direct"`, for a reader and for the consumers, and bodies made of an async iterable. */
"use strict";

(async () => {
  const lines = [];
  const log = (...texts) => lines.push(texts.join(" "));
  const shown = value => {
    if (value instanceof Uint8Array) return `Uint8Array(${new TextDecoder().decode(value)})`;
    if (value instanceof ArrayBuffer) return `ArrayBuffer(${new TextDecoder().decode(value)})`;
    if (Array.isArray(value)) return `[${value.map(shown).join(", ")}]`;
    if (value instanceof Error) {
      const isOfEngine = /null is not an object|of null/.test(value.message);
      return `${value.name} ${value.code} ${isOfEngine ? "about null" : value.message}`;
    }
    if (value instanceof Promise) return "promise";
    if (value && typeof value === "object") {
      return `{${Object.keys(value)
        .map(key => `${key}: ${shown(value[key])}`)
        .join(", ")}}`;
    }
    return JSON.stringify(value) ?? "undefined";
  };
  const outcome = async run => {
    try {
      return shown(await run());
    } catch (error) {
      return `failed ${shown(error)}`;
    }
  };
  const turn = () => new Promise(resolve => setTimeout(resolve, 1));
  const pending = async promise => {
    const nothing = {};
    const first = await Promise.race([
      promise,
      turn()
        .then(turn)
        .then(() => nothing),
    ]);
    return first === nothing ? "pending" : shown(first);
  };
  /** Some of these never settle. */
  const soon = promise =>
    Promise.race([
      promise,
      turn()
        .then(turn)
        .then(turn)
        .then(turn)
        .then(() => "pending"),
    ]);
  const direct = (source, strategy) => new ReadableStream({ type: "direct", ...source }, strategy);
  const readAll = async stream => {
    const reader = stream.getReader();
    const results = [];
    for (let i = 0; i < 12; i++) {
      const result = await outcome(() => reader.read());
      results.push(result);
      if (result.includes("done: true") || result.startsWith("failed")) break;
    }
    return results.join(" ");
  };

  const sources = {
    "nothing written": () => ({ pull: c => c.close() }),
    "end()": () => ({ pull: c => void (c.write("a"), c.end()) }),
    "a flush between": () => ({ pull: c => void (c.write("a"), c.flush(), c.write("b"), c.close()) }),
    "bytes and text": () => ({
      pull(c) {
        c.write(new Uint8Array([97, 98]));
        c.write(new Uint8Array([99]).buffer);
        c.write("\u20ac");
        c.write("");
        c.close();
      },
    }),
    "an async pull": () => ({
      async pull(c) {
        c.write("a");
        await turn();
        c.write("b");
        await c.flush();
        await turn();
        c.write("c");
        c.close();
      },
    }),
    "an async pull that does not close": () => {
      let count = 0;
      return {
        async pull(c) {
          await 0;
          if (count++ < 2) c.write(`${count}`);
          else c.close();
        },
      };
    },
    "a pull for each read": () => {
      let count = 0;
      return { pull: c => void (count++ < 3 ? c.write(`${count}`) : c.close()) };
    },
    "close(error)": () => ({ pull: c => void (c.write("a"), c.close(new RangeError("given"))) }),
    "close(error) later": () => ({
      async pull(c) {
        c.write("a");
        await turn();
        c.close(new RangeError("later"));
      },
    }),
    "error()": () => ({ pull: c => c.error?.(new RangeError("told")) }),
    "a throw": () => ({
      pull() {
        throw new RangeError("thrown");
      },
    }),
    "a throw after a write": () => ({
      pull(c) {
        c.write("a");
        throw new RangeError("thrown");
      },
    }),
    "a rejection": () => ({
      async pull(c) {
        c.write("a");
        await turn();
        throw new RangeError("rejected");
      },
    }),
    "no pull": () => ({}),
    "calls after close()": () => ({
      async pull(c) {
        const { write, end, flush, close } = c;
        write("a");
        close();
        log("after close()", shown([write("b"), end(), flush(), close()].map(it => it ?? null)));
        await turn();
        log("a turn later", shown([write("b"), end(), flush(), close()].map(it => it ?? null)));
      },
    }),
    "a chunk of a wrong type": () => ({ pull: c => c.write(5) }),
    "null": () => ({ pull: c => c.write(null) }),
  };
  for (const [name, source] of Object.entries(sources)) {
    log(name, "read:", await soon(readAll(direct(source()))));
    for (const consumer of ["text", "bytes", "json", "blob"]) {
      const result = outcome(async () => {
        const value = await direct(source())[consumer]();
        return consumer === "blob" ? value.text() : value;
      });
      const text = await soon(result);
      log(name, `${consumer}:`, consumer === "json" && text.includes("SyntaxError") ? "SyntaxError" : text);
    }
    for (const consumer of ["Array", "ArrayBuffer"]) {
      const result = outcome(() => Bun[`readableStreamTo${consumer}`](direct(source())));
      log(name, `${consumer}:`, await soon(result));
    }
  }

  {
    const calls = [];
    const hooks = {
      cancel: reason => void calls.push(`cancel ${shown(reason)}`),
      close: reason => void calls.push(`close ${shown(reason)}`),
    };
    const ends = {
      "never used, cancelled": async stream => stream.cancel("why"),
      "read, cancelled": async stream => {
        const reader = stream.getReader();
        const read = reader.read();
        log("the read is", await pending(read));
        const cancelled = reader.cancel("why");
        log("then it is", await pending(read), await outcome(() => cancelled));
      },
      closed: async stream => stream.text(),
      errored: async stream => outcome(() => stream.bytes()),
    };
    const pulls = {
      "never used, cancelled": () => calls.push("pull"),
      "read, cancelled": () => void calls.push("pull"),
      closed: c => c.close(),
      errored: c => c.close("no"),
    };
    for (const [name, run] of Object.entries(ends)) {
      const self = { type: "direct", pull: pulls[name], ...hooks };
      await run(new ReadableStream(self));
      log(name, calls.splice(0).join());
    }
  }
  {
    let controller;
    const stream = direct({ pull: c => void (controller = c) }, { highWaterMark: 4 });
    const reader = stream.getReader();
    const first = reader.read();
    const second = reader.read();
    log("two reads", await pending(first), await pending(second));
    log("write", shown(controller.write("ab")), shown(controller.write("c")));
    log("at the end of the tick", await pending(first), await pending(second));
    log("write to the second", shown(controller.write("d")), shown(controller.flush()), await pending(second));
    const written = controller.write("efgh");
    log("full", shown(written), controller.write("i") === written, controller.flush(true) === written);
    log("not taken", await pending(written));
    log("taken", shown(await reader.read()), await pending(written));
    const lost = controller.write("too late");
    await reader.cancel();
    log("cancelled", await pending(lost), shown(controller.write("x") ?? null));
  }
  {
    let controller;
    const reader = direct({ pull: c => void (controller = c) }).getReader();
    const read = reader.read();
    reader.releaseLock();
    log("released", await outcome(() => read), await outcome(() => reader.closed));
    controller.write("kept");
    controller.close();
  }
  {
    let controller;
    const stream = direct({ pull: c => void (controller = c) });
    const reader = stream.getReader();
    void reader.read();
    controller.write("a");
    controller.flush();
    controller.write("last");
    controller.end();
    log("the last chunk waits", stream[Symbol.for("nodejs.stream.readable")], shown(await reader.read()));
    log("then the end", shown(await reader.read()), await outcome(() => reader.closed));
  }
  {
    const stream = direct({ pull: c => void (c.write("a"), c.write("b"), c.close()) });
    const chunks = [];
    for await (const chunk of stream) chunks.push(shown(chunk));
    log("for await", chunks.join());
  }
  {
    let count = 0;
    const stream = () => direct({ pull: c => void (count++ % 4 < 3 ? c.write(`${count % 4}`) : c.close()) });
    const [left, right] = stream().tee();
    log("tee", await left.text(), await right.text());
    const written = [];
    await stream().pipeTo(new WritableStream({ write: chunk => void written.push(shown(chunk)) }));
    log("pipeTo", written.join());
    log("pipeThrough", await stream().pipeThrough(new TransformStream()).text());
  }
  {
    const stream = direct({ pull: c => void (c.write("a"), c.close()) });
    const reader = stream.getReader();
    const many = await reader.readMany();
    log("readMany", shown(many), shown(await reader.readMany()));
  }
  {
    const stream = direct({ pull: c => void (c.write("a"), c.close()) });
    const text = stream.text();
    log("in use", stream.locked, await outcome(() => stream.text()));
    await text;
    log("used", stream.locked, await outcome(() => stream.text()), await outcome(() => stream.bytes()));
    const once = direct({ pull: c => void (c.write("a"), c.close()) });
    const bytes = once.bytes();
    log("in use, bytes", once.locked);
    await bytes;
    log("used, bytes", once.locked, await outcome(() => once.bytes()));
  }
  for (const source of [
    { type: "direct", pull: 1 },
    { type: "direct", cancel: {} },
    { type: "direct", close: "x" },
    { type: "directly" },
  ]) {
    log("refused", await outcome(() => new ReadableStream(source)));
  }
  {
    const reads = [];
    const get = name => ({ get: () => void reads.push(name), configurable: true });
    const names = ["type", "start", "pull", "close", "cancel", "autoAllocateChunkSize"];
    const source = Object.defineProperties({}, Object.fromEntries(names.map(name => [name, get(name)])));
    Object.defineProperty(source, "type", { get: () => (reads.push("type"), "direct") });
    new ReadableStream(source, { highWaterMark: -1 });
    log("reads", reads.join());
  }

  const body = globalThis.bodyOf ?? (iterable => new Response(iterable).body);
  const iterables = {
    generator: async function* () {
      yield "a";
      await turn();
      yield new Uint8Array([98]);
      return "not a chunk";
    },
    "an iterator without return": {
      [Symbol.asyncIterator]() {
        let count = 0;
        return { next: () => ({ value: `${count}`, done: count++ > 2 }) };
      },
    },
    "null between": async function* () {
      yield null;
      yield "a";
      yield undefined;
      yield "b";
    },
    "a throw": async function* () {
      yield "a";
      throw new RangeError("in the generator");
    },
    "a wrong chunk": async function* () {
      try {
        yield 5;
      } finally {
        log("the generator is closed");
      }
    },
    "no object": { [Symbol.asyncIterator]: () => ({ next: () => 5, return: () => log("not called") }) },
    "a next that throws": {
      [Symbol.asyncIterator]: () => ({
        next() {
          throw new RangeError("in next");
        },
        return: () => log("not called"),
      }),
    },
    "a return that throws": {
      [Symbol.asyncIterator]: () => ({
        next: () => ({ value: "a", done: true }),
        return() {
          throw new RangeError("in return");
        },
      }),
    },
  };
  for (const [name, iterable] of Object.entries(iterables)) {
    log("iterable", name, await soon(outcome(() => body(iterable).text())));
    log("iterable", name, await soon(outcome(() => body(iterable).bytes())));
    log("iterable", name, await soon(readAll(body(iterable))));
  }
  {
    let state = "";
    const stream = body(
      (async function* () {
        try {
          for (;;) yield (state += "y");
        } finally {
          await turn();
          state += " closed";
        }
      })(),
    );
    const reader = stream.getReader();
    await reader.read();
    await reader.cancel("enough");
    log("cancelled", state.endsWith(" closed"));
    const unused = {
      [Symbol.asyncIterator]: () => ({
        next: () => log("not called"),
        return: value => (log("return", shown(value ?? null)), Promise.resolve({})),
      }),
    };
    await body(unused).cancel("why");
  }

  await turn();
  for (const error of globalThis.takeUncaughtErrors?.() ?? []) log("uncaught", shown(error));
  console.log(lines.join("\n"));
})();
