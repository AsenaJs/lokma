/** What own/changed-prototypes.js needs done before the classes of the streams are made: a program that got there first. */
(() => {
  "use strict";

  const asyncIteratorPrototype = Object.getPrototypeOf(Object.getPrototypeOf(async function* () {}.prototype));
  const reached = [];
  const trapped = [
    "isBYOB",
    "isByteController",
    "linksAnotherStream",
    "queueLength",
    "refusesReads",
    "awaited",
    "from",
  ];
  for (const name of trapped) {
    Object.defineProperty(Object.prototype, name, {
      __proto__: null,
      set: () => void reached.push(name),
      configurable: true,
    });
  }
  for (const name of ["next", "return"]) {
    Object.defineProperty(asyncIteratorPrototype, name, { __proto__: null, value: undefined, configurable: true });
  }
  const inherited = { get() {}, set() {}, value: "inherited", writable: true, enumerable: true, configurable: true };
  Object.assign(Object.prototype, inherited);

  globalThis.changedPrototypes = {
    reached,
    restore() {
      for (const name of [...Object.keys(inherited), ...trapped]) delete Object.prototype[name];
      for (const name of ["next", "return"]) delete asyncIteratorPrototype[name];
    },
  };
})();
