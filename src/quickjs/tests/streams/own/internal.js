/** What native code and the unit streams-bun use of the modules, and what no web platform test looks at. */
"use strict";

(async () => {
  const { Readable, DefaultController, readableBrand, createStream, nothingToRead, teeStream, startLazySource } =
    load("internal:webstreams/readable");
  const { writableBrand } = load("internal:webstreams/writable");
  const textStreamOf = load("internal:webstreams/text");
  const closedPromise = closedPromiseFunction();
  const controllerError = controllerErrorFunction();
  let checks = 0;
  const check = (isGood, name) => {
    checks++;
    if (!isGood) print(`FAIL ${name}`);
  };
  const same = (actual, expected, name) => {
    const [left, right] = [JSON.stringify(actual), JSON.stringify(expected)];
    check(left === right, `${name}: ${left} is not ${right}`);
  };
  const failure = async what => {
    try {
      await what();
      return undefined;
    } catch (error) {
      return error;
    }
  };
  const readAll = async stream => {
    const chunks = [];
    for await (const chunk of stream) chunks.push(chunk);
    return chunks;
  };
  const turn = () => new Promise(resolve => setTimeout(resolve));

  const lazy = (start, cancel = () => Promise.resolve()) => {
    const stream = new Readable();
    stream.lazySource = { start, cancel };
    return stream;
  };
  {
    let starts = 0;
    const stream = lazy(it => {
      starts++;
      const controller = new DefaultController(it, nothingToRead, 1, undefined);
      controller.enqueue("late");
      controller.close();
    });
    check(!stream.facade.locked && starts === 0, "a lazy source does not start by itself");
    same(await readAll(stream.facade), ["late"], "a lazy source gives its chunks");
    check(starts === 1, "a lazy source starts once");
  }
  for (const use of [
    stream => stream.getReader(),
    stream => new ReadableStreamDefaultReader(stream),
    stream => stream.tee(),
    stream => stream.values(),
    stream => stream.pipeThrough(new TransformStream()),
  ]) {
    const error = new Error("cannot start");
    const stream = lazy(() => {
      throw error;
    });
    check((await failure(() => use(stream.facade))) === error, `${use} throws what the start threw`);
    check(stream.state === "errored" && stream.storedError === error, `${use} errors the stream`);
    check((await failure(() => stream.facade.cancel())) === undefined, `cancel() succeeds after ${use}`);
  }
  {
    const error = new Error("cannot start");
    let aborted;
    const sink = new WritableStream({ abort: reason => void (aborted = reason) });
    const stream = lazy(() => {
      throw error;
    });
    check((await failure(() => stream.facade.pipeTo(sink))) === error, "pipeTo() rejects with what the start threw");
    check(aborted === error, "pipeTo() aborts the destination with it");
  }
  {
    let reasons = [];
    const stream = lazy(
      () => check(false, "a cancelled source does not start"),
      (it, reason) => {
        reasons.push(reason);
        return Promise.resolve(7);
      },
    );
    check((await stream.facade.cancel("why")) === undefined, "cancel() of a lazy source gives nothing");
    same(reasons, ["why"], "a lazy source is cancelled once");
    check(stream.state === "closed", "a cancelled lazy stream is closed");
  }
  {
    const stream = lazy(() => check(false, "a locked source does not start"));
    stream.isLockedWithoutReader = true;
    check(stream.facade.locked, "native code can lock without a reader");
    startLazySource(stream);
    check((await failure(() => stream.facade.getReader()))?.code === "ERR_INVALID_STATE", "that lock holds");
  }

  {
    let controller;
    const stream = new ReadableStream({ start: it => void (controller = it) }, { highWaterMark: 5 });
    controller.enqueue("a");
    controller.enqueue("b");
    const reader = stream.getReader();
    same(reader.readMany(), { value: ["a", "b"], size: 2, done: false }, "readMany() gives the queue at once");
    const pending = reader.readMany();
    check(pending instanceof Promise, "readMany() waits when the queue is empty");
    controller.enqueue("c");
    controller.enqueue("d");
    same(await pending, { value: ["c", "d"], size: 1, done: false }, "readMany() gives what came with the chunk");
    controller.close();
    same(reader.readMany(), { value: [], size: 0, done: true }, "readMany() of a closed stream");
    const bytes = new ReadableStream({
      type: "bytes",
      start(it) {
        it.enqueue(new Uint8Array([1, 2]));
        it.enqueue(new Uint8Array([3]));
        it.close();
      },
    });
    const many = bytes.getReader().readMany();
    same([many.value.map(chunk => [...chunk]), many.size, many.done], [[[1, 2], [3]], 3, false], "readMany() of bytes");
    const broken = new ReadableStream({ start: it => it.error("bad") }).getReader();
    broken.closed.catch(() => {});
    check((await failure(() => broken.readMany())) === "bad", "readMany() throws the stored error");
  }

  const bytesOf = (...chunks) =>
    readableBrand.of(
      new ReadableStream({
        start(controller) {
          for (const chunk of chunks) controller.enqueue(chunk);
          controller.close();
        },
      }),
    );
  same(
    await readAll(
      textStreamOf(
        bytesOf(
          new Uint8Array([0xef, 0xbb]),
          new Uint8Array([0xbf, 0x61, 0xe2, 0x82]),
          new Uint8Array([0xac]),
          new Uint8Array([0xc3]).buffer,
        ),
      ).facade,
    ),
    ["a", "\u20ac", "\ufffd"],
    "textStream() decodes across chunks",
  );
  {
    let cancelled;
    const source = new ReadableStream({
      start: controller => controller.enqueue(5),
      cancel: reason => void (cancelled = reason),
    });
    const text = textStreamOf(readableBrand.of(source));
    const error = await failure(() => readAll(text.facade));
    check(/not a BufferSource/.test(error?.message), "textStream() refuses a number");
    check(cancelled === error, "textStream() cancels the source with that error");
    check(!source.locked, "textStream() unlocks the source");
  }
  {
    let cancelled;
    const source = new ReadableStream({ cancel: reason => void (cancelled = reason) });
    const text = textStreamOf(readableBrand.of(source)).facade;
    check(source.locked, "textStream() locks the source");
    await text.cancel("enough");
    check(cancelled === "enough" && !source.locked, "cancel() of the text reaches the source");
  }

  {
    let controller;
    const stream = new ReadableStream({ start: it => void (controller = it) });
    const closed = closedPromise(stream);
    check(closed === closedPromise(stream) && !stream.locked, "one closed promise for a stream, without a lock");
    controller.close();
    check((await closed) === undefined, "the closed promise of a stream that closes");
    check((await failure(() => closedPromise({})))?.name === "TypeError", "closedPromise() refuses other objects");
    const broken = new ReadableStream();
    controllerError(broken, "bad");
    check((await failure(() => closedPromise(broken))) === "bad", "controllerError() errors a readable stream");
    controllerError(broken, "worse");
    check((await failure(() => broken.getReader().read())) === "bad", "controllerError() does nothing the second time");
    const writable = new WritableStream();
    const ended = closedPromise(writable);
    controllerError(writable, "bad");
    check((await failure(() => ended)) === "bad", "controllerError() errors a writable stream");
    check(
      (await failure(() => controllerError(new TransformStream(), 1)))?.name === "TypeError",
      "but no TransformStream",
    );
    const finished = new WritableStream();
    await finished.getWriter().close();
    check((await closedPromise(finished)) === undefined, "the closed promise of a closed writable stream");
    check(writableBrand.of(finished).state === "closed", "its state");
  }

  {
    const storage = {
      getStore: getAsyncContext,
      run(store, callback) {
        const before = getAsyncContext();
        setAsyncContext(store);
        try {
          return callback();
        } finally {
          setAsyncContext(before);
        }
      },
    };
    const seen = [];
    const stream = storage.run(
      "made",
      () =>
        new ReadableStream(
          {
            pull(controller) {
              seen.push(storage.getStore());
              controller.enqueue(1);
            },
            cancel: () => void seen.push(storage.getStore()),
          },
          { highWaterMark: 0 },
        ),
    );
    await turn();
    await storage.run("reading", async () => {
      const reader = stream.getReader();
      await reader.read();
      check(storage.getStore() === "reading", "the context of the reader comes back");
      await reader.cancel();
    });
    same(seen, ["made", "made"], "pull() and cancel() run in the context of the constructor");
    const written = [];
    const writer = new WritableStream({ write: () => void written.push(storage.getStore()) }).getWriter();
    await turn();
    await storage.run("writing", () => writer.write(1));
    same(written, ["writing"], "write() runs in the context of the writer");
  }

  {
    let pulls = 0;
    let cancelled;
    let stream = new ReadableStream(
      {
        pull(controller) {
          pulls++;
          controller.enqueue(pulls);
        },
        cancel: reason => void (cancelled = reason),
      },
      { highWaterMark: 0 },
    );
    const others = [];
    for (let i = 0; i < 400; i++) {
      const [left, right] = stream.tee();
      stream = left;
      others.push(right);
    }
    const reader = stream.getReader();
    same(await reader.read(), { value: 1, done: false }, "a chain of 400 tees gives the chunk");
    const all = Promise.all(others.map(other => other.cancel()));
    await reader.cancel("deep");
    await all;
    check(cancelled !== undefined, "a chain of 400 tees is cancelled down to the source");
  }
  {
    let text = bytesOf(new Uint8Array([0x61]));
    for (let i = 0; i < 2; i++) text = readableBrand.of(teeStream(text, false)[0].facade);
    same(await readAll(textStreamOf(text).facade), ["a"], "textStream() of a branch");
    const facts = createStream(nothingToRead, undefined);
    facts.bodyFacts = 3;
    same(
      teeStream(facts, true).map(it => it.bodyFacts),
      [3, 3],
      "clone() keeps the facts about a body",
    );
    const again = createStream(nothingToRead, undefined);
    again.bodyFacts = 3;
    same(
      teeStream(again, false).map(it => it.bodyFacts),
      [1, 1],
      "tee() makes streams of the program",
    );
  }

  for (const [name, use] of Object.entries({
    async reads() {
      const reader = new ReadableStream({ pull: it => it.enqueue(new Uint8Array(1000)) }).getReader();
      for (let i = 0; i < 20; i++) await reader.read();
      await reader.cancel();
    },
    async pipes() {
      let left = 20;
      const source = new ReadableStream({ pull: it => (left-- > 0 ? it.enqueue("x") : it.close()) });
      await source.pipeThrough(new TransformStream()).pipeTo(new WritableStream());
    },
    async abandoned() {
      const [first] = new ReadableStream({ type: "bytes", pull: it => it.enqueue(new Uint8Array(1000)) }).tee();
      await first.getReader({ mode: "byob" }).read(new Uint8Array(10));
      new TransformStream().writable.getWriter().write(1);
      new ReadableStream().getReader();
    },
    async iterates() {
      for await (const chunk of ReadableStream.from(Array.from({ length: 20 }, (_, i) => i))) if (chunk > 10) break;
    },
  })) {
    for (let i = 0; i < 20; i++) await use();
    await turn();
    const before = memoryUsed();
    for (let i = 0; i < 200; i++) await use();
    await turn();
    const grown = memoryUsed() - before;
    check(grown < 20_000, `${name}: 200 rounds leave ${grown} bytes`);
  }

  for (const stream of [ReadableStream, WritableStream, TransformStream, CountQueuingStrategy]) {
    const hook = stream.prototype[Symbol.for("nodejs.util.inspect.custom")];
    const thrown = await failure(() => new hook());
    check(thrown instanceof TypeError, `${stream.name}: the inspection is no constructor, ${thrown}`);
    same(
      [hook.name, hook.length, Object.getOwnPropertyNames(hook)],
      ["anonymous", 2, ["length", "name"]],
      `${stream.name}: the inspection`,
    );
  }

  const shy = function shy() {};
  shy[Symbol.for("nodejs.util.inspect.custom")] = () => {
    throw new Error("a function is not asked how it looks");
  };
  for (const [value, text] of [
    [shy, "[Function: shy]"],
    [{ a: { b: { c: { d: 1 } } } }, "{ a: { b: { c: { d: 1 } } } }"],
  ]) {
    const thrown = await failure(() => ReadableStream.from(value));
    same(
      [thrown?.code, thrown?.message],
      ["ERR_ARG_NOT_ITERABLE", `${text} must be iterable`],
      "from() of what is not iterable",
    );
  }

  {
    const events = [];
    const piped = new ReadableStream().pipeTo(new WritableStream(), {
      signal: AbortSignal.abort("r"),
      preventAbort: true,
      preventCancel: true,
    });
    piped.catch(reason => events.push(reason));
    let chain = Promise.resolve();
    for (let i = 0; i < 8; i++) chain = chain.then(() => void events.push(i));
    await chain;
    same(events, [0, "r", 1, 2, 3, 4, 5, 6, 7], "pipeTo() with nothing to abort ends at once");
  }

  for (const type of [undefined, "bytes"]) {
    const reader = new ReadableStream({
      type,
      start(controller) {
        controller.enqueue(new Uint8Array([1]));
        controller.enqueue(new Uint8Array([2]));
      },
    }).getReader();
    await turn();
    let reached = 0;
    Object.defineProperty(Array.prototype, 0, { set: () => void reached++, configurable: true });
    const { value } = reader.readMany();
    delete Array.prototype[0];
    same(
      [reached, value.length, value[0]?.[0], value[1]?.[0]],
      [0, 2, 1, 2],
      `readMany() of a ${type ?? "default"} stream reaches no setter of the program`,
    );
  }

  {
    let calls = "";
    const source = new ReadableStream({ cancel: reason => void (calls += `cancel ${reason};`) });
    const destination = new WritableStream({ abort: reason => void (calls += `abort ${reason};`) });
    const controller = new AbortController();
    const piped = source.pipeTo(destination, { signal: controller.signal });
    await turn();
    let ended = "not at all";
    Object.defineProperty(Array.prototype, 0, {
      set() {
        throw new Error("a setter of the program was reached");
      },
      configurable: true,
    });
    controller.abort("stop");
    piped.then(
      () => (ended = "fulfilled"),
      reason => (ended = reason),
    );
    for (let i = 0; i < 20; i++) await null;
    delete Array.prototype[0];
    same([ended, calls], ["stop", "abort stop;cancel stop;"], "an aborted pipe ends with a setter on arrays");
  }

  {
    const values = [new ReadableStream(), new WritableStream(), new TransformStream(), {}, new TextEncoderStream()];
    for (const [index, name] of ["readable", "writable", "transform"].entries()) {
      const brand = load(`internal:webstreams/${name}`)[`${name}Brand`];
      const known = values.map(value => brand?.of(value) !== undefined);
      same(known, values.map((_, i) => i === index || (index === 2 && i === 4)), `the brand that $inherits of native code asks for, ${name}`);
    }
  }

  {
    const bytes = length => new Uint8Array(length).fill(33);
    const textOf = async (chunks, afterwards = () => {}) => {
      const refused = [];
      const stream = new ReadableStream({
        type: "direct",
        pull(controller) {
          for (const [index, chunk] of chunks.entries()) {
            try {
              controller.write(chunk);
            } catch (error) {
              refused.push(`${index} ${error.name}`);
            }
          }
          afterwards();
          controller.end();
        },
      });
      try {
        return [await stream.text(), ...refused];
      } catch (error) {
        return [`rejected ${error.name}`, ...refused];
      }
    };
    setTextLimit(8);
    same(await textOf(["abcd", bytes(0), "efgh", "i"]), ["abcdefgh", "3 RangeError"], "too many strings in a row");
    same(await textOf(["abcd", "efghi", "efgh"]), ["abcdefgh", "1 RangeError"], "a refused write does not count");
    same(await textOf(["abcdefgh", bytes(1), "abcdefgh"]), ["rejected RangeError"], "too long in all");
    same(await textOf(["abcdefg", bytes(100)]), ["rejected RangeError"], "a write of bytes is not refused");
    const gone = bytes(9);
    same(await textOf([gone], () => gone.buffer.transfer()), ["rejected RangeError"], "bytes count when written");
    const late = new ReadableStream({
      type: "direct",
      async pull(controller) {
        await turn();
        controller.write("abcde");
        controller.write(bytes(5));
        controller.end();
      },
    });
    same((await failure(() => late.text()))?.name, "RangeError", "too long at an end that comes later");
    setTextLimit(0);
  }

  {
    const big = new Uint8Array(1 << 20);
    const small = new Uint8Array(1000).fill(7);
    let controller;
    const stream = new ReadableStream({
      type: "direct",
      pull(it) {
        controller = it;
        it.write("a");
        return new Promise(() => {});
      },
    });
    const reader = stream.getReader();
    same((await reader.read()).value.length, 1, "a chunk before the memory is full");
    controller.write("b");
    const refused = withMemory(1 << 16, () => controller.write(big));
    check(refused !== undefined, "a write that finds no memory throws");
    const error = await failure(() => controller.write(small));
    const value = error === undefined ? (await reader.read()).value : undefined;
    same(
      [error?.message, value?.length, value?.[0], value?.[1000]],
      [undefined, 1001, 98, 7],
      "and leaves the buffer as it was",
    );
  }

  {
    const FormData = natives.FormData;
    const { from } = FormData;
    const formData = () => {
      const stream = new ReadableStream({
        start(controller) {
          controller.enqueue("a=1");
          controller.close();
        },
      });
      return Bun.readableStreamToFormData(stream, "text/x");
    };
    let reads = 0;
    Object.defineProperty(FormData, "from", { get: () => (reads++, 1), configurable: true });
    const error = await failure(formData);
    same(
      [error?.name, error?.message, reads],
      ["TypeError", "FormData.from is not a function", 1],
      "a FormData.from that cannot be called",
    );
    Object.defineProperty(FormData, "from", {
      value(blob, type) {
        return [this === FormData, blob.size, type];
      },
      configurable: true,
    });
    same(await formData(), [true, 3, "text/x"], "FormData.from is called on the constructor");
    Object.defineProperty(FormData, "from", { value: from, configurable: true });
  }

  {
    const { floor } = Math;
    const stream = new ReadableStream({ type: "direct", pull() {} }, { highWaterMark: 1.5 });
    Math.floor = () => {
      throw new Error("asked");
    };
    const error = await failure(() => stream.getReader());
    Math.floor = floor;
    same(error, undefined, "a direct stream starts without Math.floor of the program");
  }

  {
    const calls = [];
    const failed = () => {
      const stream = new ReadableStream({
        type: "direct",
        pull(controller) {
          calls.push("pull");
          controller.write("x");
          controller.end();
        },
        cancel: () => void calls.push("cancel"),
        close: () => void calls.push("close"),
      });
      const reason = new Error("aborted");
      controllerError(stream, reason);
      return [stream, reason];
    };
    const uses = {
      text: stream => stream.text(),
      json: stream => stream.json(),
      bytes: stream => stream.bytes(),
      blob: stream => stream.blob(),
      arrayBuffer: stream => Bun.readableStreamToArrayBuffer(stream),
      array: stream => Bun.readableStreamToArray(stream),
      formData: stream => Bun.readableStreamToFormData(stream, "text/x"),
      read: stream => stream.getReader().read(),
      cancel: stream => stream.cancel(),
      tee: stream => stream.tee()[0].getReader().read(),
      pipe: stream => stream.pipeTo(new WritableStream()),
    };
    for (const [name, use] of Object.entries(uses)) {
      const [stream, reason] = failed();
      const error = await Promise.race([failure(() => use(stream)), turn().then(() => "still pending")]);
      check(error === reason, `${name} of a direct stream that has failed: ${error}`);
    }
    same(calls, [], "no method of its source is called");
  }

  const uncaught = takeUncaughtErrors();
  check(uncaught.length === 0, `nobody handled ${uncaught.map(String)}`);
  print(`${checks} checks`);
})().catch(error => print(`FAIL ${error}\n${error.stack}`));
