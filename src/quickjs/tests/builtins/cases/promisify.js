const { promisify } = load("node:util");
const EventEmitter = load("node:events");

const show = name => value => print(`${name} ${JSON.stringify(value)}`);
const describe = (name, original) => {
  let made;
  try {
    made = promisify(original);
  } catch (error) {
    return print(`${name} ${error.name} ${error.message}`);
  }
  const { prototype, name: called, length } = Object.getOwnPropertyDescriptors(made);
  show(name)([typeof made, called.value, length.value, made === original]);
  if (Object.getOwnPropertyDescriptor(original, "prototype")?.enumerable !== undefined)
    show(name)([made.prototype === original.prototype, prototype.writable, prototype.enumerable, prototype.configurable]);
  show(name)(Object.getPrototypeOf(made) === Object.getPrototypeOf(original));
};

function Old(first) {}
Old.prototype.own = 1;
Old.fixed = 2;
class Modern extends Old {
  static held = 3;
}
function Hidden() {}
Object.defineProperty(Hidden, "prototype", { value: null, writable: false });

describe("EventEmitter", EventEmitter);
describe("Old", Old);
describe("Modern", Modern);
describe("Hidden", Hidden);
describe("arrow", (first, second) => {});
describe("Map", Map);
describe("parseInt", parseInt);
show("kept")([promisify(Old).fixed, promisify(Modern).held, "prototype" in promisify(() => {})]);

promisify((value, done) => done(null, value))(5).then(show("result"));
promisify((value, done) => done(new RangeError(value)))("no").catch(error => show("error")([error.name, error.message]));
promisify(Modern)(1).catch(error => show("class")(error.name));
