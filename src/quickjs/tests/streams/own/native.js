/** Streams over the sources of Rust, and what Rust asks and tells a stream. A source is an object with a `kind` here. */
"use strict";

(async () => {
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
  const outcome = async what => {
    try {
      return await what();
    } catch (error) {
      return `failed ${error?.message}`;
    }
  };
  const turn = () => new Promise(resolve => setTimeout(resolve));
  const textOf = bytes => new TextDecoder().decode(bytes);
  const bytesOf = text => Uint8Array.from(text, character => character.charCodeAt());

  /** Gives `answers` one after the other. An answer writes into the slab, or returns what `pull` returns. */
  const createSource = (kind, answers = [], more = {}) => {
    const calls = [];
    const note =
      name =>
      (...values) =>
        void calls.push([name, ...values].join(" "));
    const write = (view, text) => (view.set(bytesOf(text)), text.length);
    return {
      kind,
      calls,
      slabs: [],
      start: size => (note("start")(size), 1),
      drain: () => undefined,
      pull(view, flags) {
        this.slabs.push(view);
        const answer = answers.shift();
        if (answer === undefined) return ((flags[0] = true), 0);
        return typeof answer === "string" ? write(view, answer) : answer(view, flags, write);
      },
      cancel: note("cancel"),
      updateRef: note("updateRef"),
      resumed: note("resumed"),
      lockChanged: note("lockChanged"),
      limited: note("limited"),
      ...more,
    };
  };
  const readAll = async stream => {
    const chunks = [];
    for await (const chunk of stream) chunks.push(typeof chunk === "string" ? chunk : textOf(chunk));
    return chunks;
  };

  {
    const source = createSource("file", ["ab", "c"]);
    const stream = rust.createNative(source);
    check(source.calls.length === 0 && !stream.locked, "nothing happens before the first use");
    same(rust.taggedStream(stream)[0], 2, "the tag of a file");
    check(rust.taggedStream(stream)[1] === source, "the source of a file");
    same(rust.unstarted(stream)[0], 2, "the tag of an unstarted file");
    same(await readAll(stream), ["ab", "c"], "the chunks of a file");
    same(source.calls, ["start 262144", "resumed"], "the calls to a file");
    check(source.slabs[1] === source.slabs[2], "a slab that is not full is used again");
    same(
      source.slabs.map(({ length }) => length),
      [262144, 65536, 65536],
      "the sizes of the slabs",
    );
    check(source.field1 === undefined, "a source that has ended forgets the stream");
    same(rust.unstarted(stream)[0], 0, "a started stream is one of JavaScript for who reads the source");
    same(rust.taggedStream(stream)[0], 2, "it still has its source");
  }
  {
    const full = (view, flags) => (view.fill(120), view.length);
    const source = createSource("file", [full, "z", full]);
    const chunks = await rust.readableStreamToArray(rust.createNative(source));
    same(
      chunks.map(({ length }) => length),
      [262144, 1, 65536],
      "a full slab doubles, a small read shrinks",
    );
    check(chunks[0] === source.slabs[0], "a full slab goes to the reader as it is");
    check(source.slabs[1] !== source.slabs[0] && source.slabs[1].length === 524288, "the next slab is new and larger");
  }
  {
    const source = createSource("blob", [(view, flags) => ((source.remaining = 0), view.length)], { remaining: 5 });
    const chunks = await rust.readableStreamToArray(rust.createNative(source));
    same(
      source.slabs.map(({ length }) => length),
      [5, 1],
      "a slab for a Blob has the size of what is left",
    );
    same(chunks.length, 1, "a Blob gives one chunk");
  }
  {
    const source = createSource("bytes", ["a", (view, flags) => ((flags[0] = true), new Uint8Array([98, 99]))]);
    const stream = rust.createNative(source);
    const reader = stream.getReader();
    same(textOf((await reader.read()).value), "a", "the first chunk of a byte stream");
    same(source.slabs[0].length, 16384, "the first slab is small");
    same(textOf((await reader.read()).value), "bc", "a chunk of the source's own");
    check((await reader.read()).done, "the flag ends it");
    same(source.calls.slice(0, 3), ["start 262144", "lockChanged true", "limited 262144"], "calls to a byte stream");
  }
  {
    let settle;
    const pending = () => new Promise((...both) => (settle = both));
    const source = createSource("bytes", [pending, pending]);
    const stream = rust.createNative(source);
    const reader = stream.getReader();
    const read = reader.read();
    await turn();
    source.slabs[0].set([111, 107]);
    settle[0](2);
    same(textOf((await read).value), "ok", "a pull that settles later");
    const failing = reader.read();
    await turn();
    settle[1](new RangeError("lost"));
    same((await failure(() => failing))?.message, "lost", "a pull that fails");
    same((await failure(() => reader.closed))?.message, "lost", "the stream fails with it");
    check(source.field1 === undefined, "a source that has failed forgets the stream");
    same(rust.taggedStream(stream)[0], 0, "a failed stream is one of JavaScript");
    check(rust.storedError(stream).message === "lost", "the stored error");
  }
  {
    const pending = () => new Promise(() => {});
    const source = createSource("bytes", [pending]);
    const reader = rust.createNative(source).getReader();
    const read = reader.read();
    await turn();
    const adapter = source.field1;
    check(adapter !== undefined, "the source knows whom to tell");
    rust.sourceClosed(adapter);
    check((await read).done, "a source that closes by itself ends the read");
  }
  {
    const source = createSource("file", ["a"]);
    const stream = rust.createNative(source);
    await stream.cancel("why");
    same(source.calls, ["updateRef false", "cancel why"], "cancelled before the start");
    const other = createSource("file", ["a", "b"]);
    const reader = rust.createNative(other).getReader();
    await reader.read();
    await reader.cancel("why");
    same(other.calls.slice(-2), ["updateRef false", "cancel why"], "cancelled after the start");
    const throwing = createSource("file", [], {
      cancel() {
        throw new RangeError("no");
      },
    });
    same((await failure(() => rust.createNative(throwing).cancel()))?.message, "no", "an error of cancel()");
  }
  {
    const source = createSource("bytes", ["a", "b"]);
    const stream = rust.createNative(source);
    const reader = stream.getReader();
    await reader.read();
    reader.releaseLock();
    same(source.calls.slice(-2), ["lockChanged false", "updateRef false"], "a released reader lets go of the loop");
    same(await readAll(stream), ["b"], "the next reader goes on");
  }
  {
    const whole = createSource("blob", [], { start: () => bytesOf("whole") });
    same(await readAll(rust.createNative(whole)), ["whole"], "a source that gives everything at the start");
    const empty = createSource("blob", [], { start: () => 0 });
    same(await readAll(rust.createNative(empty)), [], "a source without bytes");
    const drained = createSource("bytes", ["b"], { drain: () => ((drained.drain = () => undefined), bytesOf("a")) });
    same(await readAll(rust.createNative(drained)), ["a", "b"], "bytes that were waiting at the start");
    const failing = createSource("file", [], {
      start() {
        throw new RangeError("cannot open");
      },
    });
    const stream = rust.createNative(failing);
    same((await failure(() => stream.getReader()))?.message, "cannot open", "a source that does not start");
    check(rust.isDisturbed(stream), "that counts as a read");
    const wrong = createSource("file", [() => "text"]);
    same((await failure(() => readAll(rust.createNative(wrong))))?.code, "ERR_INVALID_STATE", "a wrong result");
  }
  {
    const answers = () => ["\xef\xbb\xbfa\xe2", "\x82", "\xac", "\xe2\x82"];
    const stream = rust.createNativeText(createSource("bytes", answers()));
    same(await readAll(stream), ["a", "\u20ac", "\ufffd"], "the text of a source");
    const whole = createSource("blob", [], { start: () => bytesOf("\xef\xbb\xbfa\xe2") });
    same(await readAll(rust.createNativeText(whole)), ["a\ufffd"], "the text of a source that gives everything");
    const text = createSource("bytes", ["ab"], { text: () => check(false, "not for a stream of text") });
    same(await rust.createNativeText(text).text(), "ab", "text() of a stream of text");
  }

  for (const method of ["text", "json", "bytes", "blob", "arrayBuffer"]) {
    const consume = stream => (method === "arrayBuffer" ? rust.readableStreamToArrayBuffer(stream) : stream[method]());
    const untouched = { start: () => check(false, `${method}() starts nothing`) };
    const result = { result: method };
    const settled = Promise.resolve(result);
    const quick = createSource("bytes", [], { ...untouched, [method]: () => settled });
    let stream = rust.createNative(quick);
    check(consume(stream) === settled, `${method}() gives the promise of the source`);
    check(rust.isDisturbed(stream) && !stream.locked, `${method}() leaves a stream that was used`);
    check(stream[Symbol.for("nodejs.stream.readable")] === false, `${method}() closes the stream`);
    same((await failure(() => consume(stream)))?.code, "ERR_INVALID_STATE", `${method}() twice`);

    let settle;
    const slow = createSource("bytes", [], {
      ...untouched,
      [method]: () => new Promise((...both) => (settle = both)),
    });
    stream = rust.createNative(slow);
    const promise = consume(stream);
    check(stream.locked && rust.isLocked(stream), `${method}() locks the stream`);
    settle[0](result);
    check((await promise) === result && !stream.locked, `${method}() that takes a while`);
    stream = rust.createNative(slow);
    const failing = consume(stream);
    settle[1](new RangeError("cut off"));
    same((await failure(() => failing))?.message, "cut off", `${method}() that fails`);
    check(!stream.locked, `${method}() that fails unlocks the stream`);

    const throwing = createSource("bytes", [], {
      [method]() {
        throw new RangeError("at once");
      },
    });
    stream = rust.createNative(throwing);
    let thrown;
    try {
      consume(stream);
    } catch (error) {
      thrown = error;
    }
    check(thrown?.message === "at once" && !rust.isDisturbed(stream), `${method}() that throws leaves the stream`);
  }
  {
    const started = rust.createNative(createSource("bytes", ["4", "2"], { text: () => check(false, "too late") }));
    started.getReader().releaseLock();
    same(await started.text(), "42", "a started stream is read chunk by chunk");
  }

  {
    const stream = new ReadableStream();
    same(rust.taggedStream(stream), [0, null], "the tag of a stream of JavaScript");
    same(rust.unstarted(stream), [0, null], "it is never unstarted");
    for (const value of [undefined, null, 1, "a", {}, [], Object.create(stream), new Proxy(stream, {}), () => {}]) {
      check(!rust.isStream(value) && rust.taggedStream(value)[0] === -1, "no stream");
      const { [Symbol.asyncIterator]: method } = Object(value ?? {});
      if (method === undefined) same(rust.tagged(value)[0], -1, "nothing that can be made a stream");
      else same((await failure(() => rust.tagged(value)))?.code, "ERR_INVALID_THIS", "it inherits an iterator method");
      check(!rust.isLocked(value) && !rust.isDisturbed(value) && rust.bodyFacts(value) === 0, "no answer for it");
      check(rust.teeBody(value) === false && rust.storedError(value) === undefined, "nothing to do with it");
      rust.setBodyFacts(value, 1);
      rust.markConsumedAsBody(value);
      rust.closeConsumedAsBody(value);
      rust.cancel(value);
      rust.errorStream(value, 1);
      rust.cancelWithReason(value, 1);
      check(!rust.tryLockNative(value), "it cannot be locked");
    }
    check(rust.isStream(stream) && rust.tagged(stream)[1] === stream, "a stream is one");
    const subclass = new (class extends ReadableStream {})();
    check(rust.isStream(subclass), "a stream of a subclass is one");
    check(rust.isStream(Object.freeze(new ReadableStream())), "a frozen stream is one");
    check(rust.isStream(rust.tagged(async function* () {})[1]), "a generator function becomes one");
    const getter = {
      get [Symbol.asyncIterator]() {
        throw new RangeError("in a getter");
      },
    };
    same((await failure(() => rust.tagged(getter)))?.message, "in a getter", "an iterable that throws");
  }
  {
    const stream = new ReadableStream();
    const reader = stream.getReader();
    const read = reader.read();
    check(rust.isLocked(stream) && rust.isDisturbed(stream), "a stream that is read");
    rust.cancel(stream);
    check((await read).done, "cancel() ends the read");
    let reason;
    const cancelled = new ReadableStream({ cancel: it => void (reason = it) });
    rust.cancel(cancelled);
    check(reason === undefined, "cancel() leaves a stream without a reader");
    cancelled.getReader();
    rust.cancel(cancelled);
    check(reason.name === "AbortError", "the reason of cancel()");
    rust.cancelWithReason(new ReadableStream({ cancel: it => void (reason = it) }), "mine");
    same(reason, "mine", "the reason of Rust");
    rust.cancelWithReason(new ReadableStream({ cancel: () => Promise.reject("nobody hears this") }), 1);

    const failed = new ReadableStream();
    const failedRead = failed.getReader().read();
    rust.errorStream(failed, new RangeError("broken"));
    same((await failure(() => failedRead))?.message, "broken", "error() reaches the read");
    rust.setBodyFacts(failed, 7);
    same(rust.bodyFacts(failed), 7, "the facts of a body");
  }
  {
    const closed = rust.emptyStream();
    check(rust.isClosedUnread(closed) && !closed.locked, "an empty stream");
    same(await readAll(closed), [], "it gives nothing");
    check(!rust.isClosedUnread(closed), "it was read");
    const used = rust.usedStream(true);
    check(used.locked && rust.isDisturbed(used), "a stream that was used");
    const busy = rust.usedStream(false);
    check(busy.locked && !rust.isDisturbed(busy), "a stream that is used");
    const failed = rust.erroredStream(new RangeError("gone"));
    same((await failure(() => failed.text()))?.message, "gone", "a stream that has failed");
    check(rust.storedError(rust.erroredStream(undefined)) === undefined, "it can fail with nothing");
    same(await readAll(rust.fromDecodedText("abc")), ["abc"], "a stream of a text");
    same(await readAll(rust.fromDecodedText("")), [], "a stream of an empty text");
    const bytes = new ReadableStream({
      start: c => (c.enqueue(bytesOf("\xe2\x82")), c.enqueue(bytesOf("\xac")), c.close()),
    });
    same(await readAll(rust.textDecodeFrom(bytes)), ["\u20ac"], "the text of a stream");
    check((await failure(() => rust.textDecodeFrom({}))) instanceof TypeError, "the text of no stream");
  }
  {
    const stream = rust.createNative(createSource("bytes", ["a"]));
    rust.setBodyFacts(stream, 3);
    const [left, right] = rust.teeBody(stream);
    same([rust.bodyFacts(left), rust.bodyFacts(right)], [3, 3], "both branches have the facts");
    same([await left.text(), await right.text()], ["a", "a"], "both branches have the bytes");
    const locked = new ReadableStream();
    locked.getReader();
    same((await failure(() => rust.teeBody(locked)))?.code, "ERR_INVALID_STATE", "a locked stream has no branches");
  }
  {
    const source = createSource("bytes", ["a"]);
    const stream = rust.createNative(source);
    rust.closeConsumedAsBody(stream);
    check(stream.locked && rust.isDisturbed(stream), "a stream that Rust consumed");
    same((await failure(() => stream.text()))?.message.includes("already been used"), true, "it says that it was used");
    same(source.calls, [], "its source is not called");
    const marked = new ReadableStream();
    rust.markConsumedAsBody(marked);
    check(marked.locked && (await failure(() => marked.getReader())) !== undefined, "a stream that a body has");
  }
  {
    const source = createSource("bytes", ["a"]);
    const stream = rust.createNative(source);
    check(rust.tryLockNative(stream), "an unstarted stream can be locked");
    check(!rust.tryLockNative(stream), "but not twice");
    check(stream.locked && rust.isDisturbed(stream) && source.field4 === stream, "the source knows the stream");
    check((await failure(() => stream.getReader())) !== undefined, "nobody else reads it");
    rust.endLockedStream(source);
    check(stream[Symbol.for("nodejs.stream.readable")] === false, "the source ends it");
    check(source.field4 === undefined, "and forgets it");
    rust.endLockedStream(source);
    const other = createSource("file", ["a"]);
    const failing = rust.createNative(other);
    rust.tryLockNative(failing);
    rust.endLockedStream(other, new RangeError("write failed"));
    same(rust.storedError(failing)?.message, "write failed", "the source fails it");
    const started = rust.createNative(createSource("bytes", ["a"]));
    started.getReader().releaseLock();
    check(!rust.tryLockNative(started), "a started stream cannot be locked");
  }
  {
    const source = createSource("file", ["a"]);
    const stream = rust.createNative(source);
    check(rust.transferToNative(stream) === source, "node:stream gets the source");
    check(stream.locked && rust.isDisturbed(stream), "and the stream is locked");
    check(rust.transferToNative(stream) === undefined, "only once");
    await rust.cancelWithReason(stream, "why");
    same(source.calls, [], "the stream does not cancel it any more");
    const text = rust.createNativeText(createSource("bytes", ["a"]));
    check(rust.transferToNative(text) === undefined && !text.locked, "a stream of text keeps its source");
    check(rust.transferToNative(new ReadableStream()) === undefined, "a stream of JavaScript has none");
  }
  {
    const stream = rust.createNative(createSource("bytes", ["ab"]));
    rust.setBodyFacts(stream, 5);
    stream.getReader().releaseLock();
    const blob = await rust.toBodyBlob(stream, "text/plain");
    same([blob.type, blob.facts, await blob.text()], ["text/plain", 5, "ab"], "the Blob of a body");
    const form = await rust.readableStreamToFormData(new Blob(["x"]) && rust.fromDecodedText("x"), "boundary");
    same([await form.blob.text(), form.contentType], ["x", "boundary"], "the FormData of a body");
  }
  {
    const { close } = load("internal:webstreams/entry");
    const closed = () => {
      const stream = rust.createNative(createSource("bytes", ["a"]));
      close(stream);
      return stream;
    };
    const text = closed();
    same(await outcome(() => text.text()), "", "text() of a closed native stream that nothing has started");
    check(!text.locked, "it is not locked afterwards");
    const bytes = closed();
    same(await outcome(async () => (await bytes.bytes()).length), 0, "bytes() of one");
    check(!bytes.locked, "nor after bytes()");
  }
  {
    const round = async () => {
      const source = createSource("bytes", ["ab", "c"]);
      await rust.createNative(source).text();
      const reader = rust.createNative(createSource("file", ["ab", "c"])).getReader();
      await reader.read();
      const pending = rust.createNative(createSource("bytes", [() => new Promise(() => {})])).getReader();
      void pending.read();
      void rust.createNative(createSource("blob", [], { remaining: 1 }));
      await turn();
    };
    for (let i = 0; i < 5; i++) await round();
    const before = memoryUsed();
    for (let i = 0; i < 100; i++) await round();
    const growth = memoryUsed() - before;
    check(growth < 40_000, `400 streams leave ${growth} bytes`);
  }

  const uncaught = takeUncaughtErrors();
  same(uncaught.map(String), [], "no uncaught error");
  print(`${checks} checks`);
})().catch(error => print(`FAIL ${error}\n${error?.stack}`));
