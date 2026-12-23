/// What the addon beside this file does, printed line by line. `prepare.ts` runs it on Node, `../v8.c` on the engine.
function check(addon, collect, print) {
  const attempt = body => {
    try {
      return body();
    } catch (error) {
      return `${error.name}: ${error.message}`;
    }
  };
  const flags = (object, key) => {
    const found = Object.getOwnPropertyDescriptor(object, key);
    return found && ["writable", "enumerable", "configurable"].filter(flag => found[flag]).join(" ");
  };
  const { Counter, Derived } = addon;

  const object = {};
  print("identity", addon.identity(object, {}), addon.identity("a" + "b".repeat(20), 1), addon.identity(Symbol("s"), object));

  const counter = new Counter(5);
  print("counter", counter.add(2), counter.value, counter instanceof Counter, Object.keys(counter).join());
  counter.value = 40;
  print("setter", counter.value, counter.add(1), delete counter.value, counter.value);
  print("class", Counter.name, Counter.length, String(Counter), Object.getOwnPropertyNames(Counter).join());
  print("static", Counter.kind, flags(Counter, "kind"), "|", flags(Counter, "prototype"), "|", flags(Counter, "name"), "|", flags(Counter, "length"));
  print("prototype", Object.getOwnPropertyNames(Counter.prototype).join(), flags(Counter.prototype, "constructor"), flags(Counter.prototype, "add"));
  print("method", Counter.prototype.add.name, Counter.prototype.add.length);
  print("signature", attempt(() => Counter.prototype.add.call({}, 1)), attempt(() => Counter.prototype.add.call(null, 1)));
  print("without new", attempt(() => Counter(1)));

  class Script extends Counter {
    twice() {
      return this.add(this.value);
    }
  }
  const script = new Script(4);
  print("extends", script.twice(), script instanceof Counter, script.constructor === Script);

  const derived = new Derived(1);
  print("inherits", derived.add(1), derived instanceof Counter, Object.getPrototypeOf(Derived.prototype) === Counter.prototype);
  print("own method", derived.describe(), attempt(() => Derived.prototype.describe.call(counter)));
  print("accessor of the parent", Object.getOwnPropertyNames(derived).join(), derived.value);
  print("made", addon.made instanceof Derived, addon.made.own, flags(addon.made, "own"), Object.keys(addon.made).join());

  print("scopes", Object.values(addon.scopes()).map(made => made[0]).join());
  print("churn", addon.churn({ name: "first" }).join());
  print("read weak", addon.readWeak({ held: { name: "weak" } }));
  print("return a global", addon.returnGlobal()[0], addon.returnGlobal(() => addon.escaped() && 1)[0]);
  print("escaped", addon.escaped().map(value => value && value[0]).join());
  print("throws through", attempt(() => addon.caught(() => { throw new RangeError("from script"); })), addon.caught(() => 5));
  print("throws undefined", attempt(() => { try { addon.caught(() => { throw undefined; }); } catch (error) { return String(error); } }));

  const many = addon.arguments(...Array.from({ length: 1000 }, (_, i) => i / 2));
  print("arguments", many.length, many.last, many.missing, many.isConstruct, many.newTarget);
  const constructed = new addon.arguments("only");
  print("constructed", constructed.length, constructed.last, constructed.isConstruct, constructed.newTarget === addon.arguments);
  print("plain", addon.plain.length, JSON.stringify(addon.plain.name), "prototype" in addon.plain, attempt(() => new addon.plain()).split(":")[0]);
  print("empty", addon.Empty(), typeof new addon.Empty(), JSON.stringify(addon.Empty.name), String(addon.Empty));
  const deep = depth => (depth ? addon.caught(() => deep(depth - 1)) + 1 : 0);
  print("nested", deep(8));

  (() => {
    for (let i = 0; i < 100; i++) new Counter(i);
    addon.weak().self = 1;
  })();
  const held = (() => {
    const made = new Counter(9);
    made.hold();
    return new WeakRef(made);
  })();
  return () => {
    collect();
    print("collected", addon.collected(), addon.alive() < 20, held.deref()?.add(1));
    held.deref().letGo();
    print("still used", counter.value, script.value, derived.value);
  };
}

if (typeof module === "object") module.exports = check;
