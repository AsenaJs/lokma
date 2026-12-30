/** Streams over the bytes of a Blob sleep until JavaScript asks for more than the object: whoever looks at one must not see that, whatever is asked first, and whatever Rust has done before. */
"use strict";

(async () => {
  let checks = 0;
  const check = (isGood, name) => {
    checks++;
    if (!isGood) print(`FAIL ${name}`);
  };
  const failure = async what => {
    try {
      await what();
      return undefined;
    } catch (error) {
      return error;
    }
  };
  const textOf = async stream => {
    let text = "";
    for await (const chunk of stream) text += new TextDecoder().decode(chunk);
    return text;
  };
  const createSource = text => ({
    kind: "blob",
    calls: [],
    remaining: text.length,
    start: () => text.length,
    drain: () => undefined,
    pull(view, flags) {
      for (let i = 0; i < text.length; i++) view[i] = text.charCodeAt(i);
      this.remaining = 0;
      flags[0] = true;
      return text.length;
    },
    cancel(reason) {
      this.calls.push(["cancel", reason]);
    },
    updateRef() {},
    text: () => Promise.resolve(text),
  });
  const sleeping = (text = "abc") => rust.createNative(createSource(text));
  rust.createNative(createSource("the first one loads the modules"));

  {
    const stream = sleeping();
    check(stream instanceof ReadableStream && Object.getPrototypeOf(stream) === ReadableStream.prototype, "the class");
    check(Reflect.ownKeys(stream).length === 0 && Object.isExtensible(stream), "the object has nothing of its own");
    check(String(stream) === "[object ReadableStream]" && rust.isStream(stream), "the name");
    check((await textOf(stream)) === "abc", "the bytes");
    check(rust.isDisturbed(stream) && !stream.locked, "read to its end");
  }
  const first = {
    locked: stream => stream.locked === false,
    getReader: async stream => {
      const reader = stream.getReader();
      const { done, value } = await reader.read();
      return stream.locked && !done && value.length === 3 && (await reader.read()).done;
    },
    tee: async stream => (await Promise.all(stream.tee().map(textOf))).join() === "abc,abc",
    cancel: async stream => (await stream.cancel("why")) === undefined && rust.isDisturbed(stream) && !stream.locked,
    pipeTo: async stream => {
      let size = 0;
      await stream.pipeTo(new WritableStream({ write: chunk => void (size += chunk.length) }));
      return size === 3;
    },
    pipeThrough: async stream => {
      const { readable } = stream.pipeThrough(new TextDecoderStream());
      return readable === undefined && stream.locked;
    },
    values: async stream => (await textOf(stream.values({ preventCancel: true }))) === "abc",
    lock: stream => rust.tryLockNative(stream) && stream.locked && rust.isDisturbed(stream),
    frozen: async stream => (await textOf(Object.freeze(stream))) === "abc",
    expando: async stream => ((stream.mine = 5), (await textOf(stream)) === "abc" && stream.mine === 5),
    text: async stream => (await rust.readableStreamToText(stream)) === "abc" && stream.locked,
    facts: stream => (rust.setBodyFacts(stream, 5), !stream.locked && rust.bodyFacts(stream) === 5),
    inherits: async stream => (await failure(() => Object.create(stream).getReader())) instanceof TypeError,
  };
  for (const [name, use] of Object.entries(first)) check(await use(sleeping()), `${name} first`);

  const taken = {
    locked: stream => stream.locked,
    getReader: async stream => (await failure(() => stream.getReader())) instanceof TypeError,
    tee: async stream => (await failure(() => stream.tee())) instanceof TypeError,
    cancel: async stream => (await failure(() => stream.cancel())) instanceof TypeError,
    disturbed: stream => rust.isDisturbed(stream) && rust.isLocked(stream) && !rust.isClosedUnread(stream),
    native: stream => rust.unstarted(stream)[0] === 0,
    lock: stream => !rust.tryLockNative(stream),
    again: stream => (rust.closeConsumedAsBody(stream), stream.locked),
    marked: stream => (rust.markConsumedAsBody(stream), stream.locked),
  };
  for (const [name, use] of Object.entries(taken)) {
    for (const [when, before] of [
      ["asleep", () => {}],
      ["awake", stream => void stream.locked],
    ]) {
      const stream = sleeping();
      before(stream);
      rust.closeConsumedAsBody(stream);
      check(await use(stream), `${name} of a stream whose bytes were taken, ${when}`);
      check(stream.locked && rust.isDisturbed(stream), `${name} leaves it taken, ${when}`);
    }
  }
  {
    const streams = Array.from({ length: 50 }, (_, i) => sleeping("n" + i));
    const texts = await Promise.all(streams.map(textOf));
    check(texts.every((text, i) => text === "n" + i), "each has its own bytes");
  }
  print(`${checks} checks`);
})().catch(error => print(`FAIL ${error}\n${error?.stack}`));
