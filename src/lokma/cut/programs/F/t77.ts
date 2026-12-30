const define = Object.defineProperty.bind(Object);
const root: any = globalThis;
const KEY = Symbol.for("mine");
class Own {
  one = 1;
  constructor() {
    define(root, KEY, { value: this, writable: false, enumerable: false, configurable: false });
  }
}
new Own();
Object.defineProperty(globalThis, "mine", { value: (x: number) => x + root[KEY].one, configurable: true });
Reflect.defineProperty(globalThis, "other", { value: "o", writable: true });
console.log(root[KEY].one, root.mine(2), root.other, Object.getOwnPropertyDescriptor(globalThis, KEY)!.writable);
try {
  root[KEY] = 2;
} catch (error: any) {
  console.log(error.name);
}
