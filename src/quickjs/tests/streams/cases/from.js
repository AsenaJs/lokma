/** What `ReadableStream.from()` takes from an iterator, and in how many microtasks. The stock bun gives the expected lines. */
"use strict";

globalThis.print ??= console.log;
(async () => {
  const ticks = async (name, run) => {
    let settled;
    let promise;
    try {
      promise = run();
    } catch (e) {
      print(`${name}: throws ${e}`);
      return;
    }
    let turn = 0;
    promise.then(
      v => (settled = `${turn} ${JSON.stringify(v)}`),
      e => (settled = `${turn} rejected ${e}`),
    );
    for (; turn < 40; turn++) await null;
    print(`${name}: ${settled}`);
  };
  const sync = methods => ({ [Symbol.iterator]: () => methods });
  const asyncOf = methods => ({ [Symbol.asyncIterator]: () => methods });
  const from = it => ReadableStream.from(it);
  await ticks("cancel []", () => from([]).cancel("r"));
  await ticks("cancel sync without return", () => from(sync({ next: () => ({ value: 1, done: false }) })).cancel("r"));
  await ticks("cancel sync return null", () => from(sync({ next() {}, return: null })).cancel("r"));
  await ticks("cancel sync return", () =>
    from(sync({ next() {}, return: value => ({ value, done: true }) })).cancel("r"),
  );
  await ticks("cancel sync return primitive", () => from(sync({ next() {}, return: () => 1 })).cancel("r"));
  await ticks("cancel sync return throws", () =>
    from(
      sync({
        next() {},
        return() {
          throw "x";
        },
      }),
    ).cancel("r"),
  );
  await ticks("cancel sync return not callable", () => from(sync({ next() {}, return: 1 })).cancel("r"));
  await ticks("cancel sync return getter throws", () =>
    from(
      sync({
        next() {},
        get return() {
          throw "x";
        },
      }),
    ).cancel("r"),
  );
  await ticks("cancel sync return rejected value", () =>
    from(sync({ next() {}, return: () => ({ value: Promise.reject("x"), done: true }) })).cancel("r"),
  );
  await ticks("cancel async without return", () => from(asyncOf({ next() {} })).cancel("r"));
  await ticks("cancel async return", () =>
    from(asyncOf({ next() {}, return: async value => ({ value }) })).cancel("r"),
  );
  await ticks("cancel async return primitive", () => from(asyncOf({ next() {}, return: () => 1 })).cancel("r"));
  await ticks("cancel async return promise of primitive", () =>
    from(asyncOf({ next() {}, return: async () => 1 })).cancel("r"),
  );
  await ticks("cancel async return not callable", () => from(asyncOf({ next() {}, return: 1 })).cancel("r"));
  const read = it => from(it).getReader().read();
  await ticks("read array", () => read([1]));
  await ticks("read empty", () => read([]));
  await ticks("read promise", () => read([Promise.resolve(1)]));
  await ticks("read rejected", () => read([Promise.reject("x")]));
  await ticks("read string", () => read("ab"));
  await ticks("read sync primitive", () => read(sync({ next: () => 1 })));
  await ticks("read sync next not callable", () => read(sync({ next: 1 })));
  await ticks("read sync next throws", () =>
    read(
      sync({
        next() {
          throw "x";
        },
      }),
    ),
  );
  await ticks("read sync value getter throws", () =>
    read(
      sync({
        next: () => ({
          done: false,
          get value() {
            throw "x";
          },
        }),
      }),
    ),
  );
  await ticks("read async", () => read(asyncOf({ next: async () => ({ value: 1 }) })));
  await ticks("read async direct result", () => read(asyncOf({ next: () => ({ value: 1 }) })));
  await ticks("read async primitive", () => read(asyncOf({ next: () => 1 })));
  await ticks("read async promise of primitive", () => read(asyncOf({ next: async () => 1 })));
  await ticks("read async next not callable", () => read(asyncOf({ next: 1 })));
  const p = Promise.resolve(5);
  Object.defineProperty(p, "then", {
    get() {
      throw "then";
    },
  });
  await ticks("read promise with own then", () => read([p]));
  class Sub extends Promise {}
  await ticks("read subclass", () => read([Sub.resolve(1)]));
  const q = Promise.resolve(6);
  Object.defineProperty(q, "constructor", {
    get() {
      throw "constructor";
    },
  });
  await ticks("read promise with throwing constructor", () => read([q]));
  await ticks("read thenable", () =>
    read([
      {
        then(f) {
          f(7);
        },
      },
    ]),
  );
  await ticks("read rejected closes", async () => {
    const calls = [];
    const s = from(
      sync({
        next: () => ({ value: Promise.reject("x"), done: false }),
        return() {
          calls.push("return");
          return {};
        },
      }),
    );
    await s
      .getReader()
      .read()
      .catch(e => calls.push(e));
    return calls;
  });
  await ticks("read throwing constructor closes", async () => {
    const calls = [];
    const s = from(
      sync({
        next: () => ({ value: q, done: false }),
        return() {
          calls.push("return");
          return {};
        },
      }),
    );
    await s
      .getReader()
      .read()
      .catch(e => calls.push(e));
    return calls;
  });
})();
