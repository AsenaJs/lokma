/** The modules load after the program has changed the prototypes, and nothing of theirs has come from a change. */
"use strict";

(async () => {
  const modules = [
    "readable",
    "bytes",
    "writable",
    "transform",
    "strategies",
    "iterate",
    "tee",
    "pipe",
    "text",
    "native",
    "direct",
    "consumers",
    "sink",
    "iterable",
    "entry",
    "codec",
  ];
  const loaded = Object.fromEntries(modules.map(name => [name, load(`internal:webstreams/${name}`)]));
  const { reached, restore } = changedPrototypes;
  restore();

  let checks = 0;
  const check = (isGood, name) => {
    checks++;
    if (!isGood) print(`FAIL ${name}`);
  };
  const same = (actual, expected, name) => {
    const [left, right] = [JSON.stringify(actual), JSON.stringify(expected)];
    check(left === right, `${name}: ${left} is not ${right}`);
  };
  const flags = (object, key) => {
    const descriptor = Object.getOwnPropertyDescriptor(object, key);
    if (descriptor === undefined) return "none";
    return ["writable", "enumerable", "configurable"].map(flag => (descriptor[flag] ? flag[0] : "-")).join("");
  };

  same(reached, [], "no setter of the program was reached");

  const classes = [
    ByteLengthQueuingStrategy,
    CountQueuingStrategy,
    ReadableByteStreamController,
    ReadableStream,
    ReadableStreamBYOBReader,
    ReadableStreamBYOBRequest,
    ReadableStreamDefaultController,
    ReadableStreamDefaultReader,
    TransformStream,
    TransformStreamDefaultController,
    WritableStream,
    WritableStreamDefaultController,
    WritableStreamDefaultWriter,
  ];
  for (const { name, prototype } of classes) {
    same(flags(prototype, "constructor"), "w-c", `${name}: constructor`);
    check(prototype.constructor.name === name, `${name}: the constructor stays`);
    same(flags(prototype, Symbol.toStringTag), "--c", `${name}: toStringTag`);
    same(flags(prototype, Symbol.for("nodejs.util.inspect.custom")), "w-c", `${name}: inspection`);
  }
  for (const { name } of classes) same(flags(globalThis[name], "prototype"), "---", `${name}: prototype`);
  same(flags(ReadableStream.prototype, Symbol.asyncIterator), "w-c", "asyncIterator");
  for (const state of ["readable", "errored", "disturbed"]) {
    const key = Symbol.for(`nodejs.stream.${state}`);
    same(flags(ReadableStream.prototype, key), "--c", state);
    check(Object.getOwnPropertyDescriptor(ReadableStream.prototype, key).get.name === "get ", `${state}: name`);
  }

  const { readableBrand, teeStream } = loaded.readable;
  const hasOwnFact = (object, name, value) => {
    const prototype = Object.getPrototypeOf(object);
    same([flags(prototype, name), prototype[name]], ["wec", value], `${prototype.constructor.name}.${name}`);
  };
  const algorithmsOf = stream => readableBrand.of(stream).controller.algorithms;

  const script = new ReadableStream({ pull: it => it.enqueue(1) });
  hasOwnFact(readableBrand.of(script).controller, "isByteController", false);
  hasOwnFact(algorithmsOf(script), "linksAnotherStream", false);
  script.getReader();
  hasOwnFact(readableBrand.of(script).reader, "isBYOB", false);

  const bytes = new ReadableStream({ type: "bytes", pull: it => it.enqueue(new Uint8Array([7])) });
  hasOwnFact(readableBrand.of(bytes).controller, "isByteController", true);
  const byob = bytes.getReader({ mode: "byob" });
  hasOwnFact(readableBrand.of(bytes).reader, "isBYOB", true);
  same([...(await byob.read(new Uint8Array(4))).value], [7], "a BYOB read");

  hasOwnFact(algorithmsOf(ReadableStream.from([1])), "linksAnotherStream", false);
  const [branch] = teeStream(readableBrand.of(new ReadableStream()), false);
  hasOwnFact(branch.controller.algorithms, "linksAnotherStream", true);
  hasOwnFact(algorithmsOf(new TransformStream().readable), "linksAnotherStream", false);
  hasOwnFact(loaded.text(readableBrand.of(new ReadableStream())).controller.algorithms, "linksAnotherStream", true);

  const fields = ["state", "reader", "writer", "controller", "first", "last", "length", "codec", "facade", "readable"];
  const inherited = [];
  for (const name of fields) {
    const set = () => void inherited.push(name);
    Object.defineProperty(Object.prototype, name, { __proto__: null, configurable: true, get: () => undefined, set });
  }
  try {
    new ReadableStream().getReader();
    new WritableStream().getWriter();
    new TransformStream();
  } finally {
    for (const name of fields) delete Object.prototype[name];
  }
  same(inherited, [], "no field of a new stream goes to a setter of Object.prototype");

  const direct = new ReadableStream({ type: "direct", pull: it => void (it.write("a"), it.close()) });
  const directReader = direct.getReader();
  for (const [name, value] of [
    ["isByteController", false],
    ["queueLength", 0],
  ]) {
    hasOwnFact(readableBrand.of(direct).controller, name, value);
  }
  same((await directReader.readMany()).value.length, 1, "a direct stream");
  for (const stream of [script, bytes]) hasOwnFact(readableBrand.of(stream).controller, "refusesReads", false);
  const source = {
    kind: "bytes",
    start: () => 1,
    drain() {},
    lockChanged() {},
    updateRef() {},
    limited() {},
    cancel() {},
  };
  const native = rust.createNative(source);
  native.getReader();
  hasOwnFact(algorithmsOf(native), "linksAnotherStream", false);

  const iterator = ReadableStream.from([1, 2]).values();
  for (const name of ["next", "return"]) same(flags(Object.getPrototypeOf(iterator), name), "wec", name);
  same(await iterator.next(), { value: 1, done: false }, "the iterator reads");
  same(await iterator.return(3), { value: 3, done: true }, "the iterator returns");

  print(`${checks} checks`);
})().catch(error => print(`FAIL ${error}\n${error.stack}`));
