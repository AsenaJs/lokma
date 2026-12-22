const primordials = load("internal:primordials");
const {
  SafeMap,
  SafeSet,
  SafeWeakMap,
  SafePromiseAllReturnVoid,
  SafePromiseAllReturnArrayLike,
  SafeArrayIterator,
  SafeStringIterator,
  uncurryThis,
} = primordials;

print(Object.keys(primordials).join());
for (const [name, value] of Object.entries(primordials))
  print(`${name} ${typeof value} ${value?.name} ${value?.length}`);

const map = new SafeMap([
  [1, "a"],
  [2, "b"],
]);
print([...map].join("|"));
print([...map.keys(), ...map.values()].join());
print(map.get(1) + map.size + map.has(3));
print(Object.getPrototypeOf(SafeMap.prototype));
print(Object.isFrozen(SafeMap) && Object.isFrozen(SafeMap.prototype));
print(Reflect.ownKeys(SafeMap.prototype).map(String).sort().join());
const set = new SafeSet([3, 1, 3]);
print([...set].join() + [...set.entries()].join("|"));
const key = {};
print(new SafeWeakMap([[key, 5]]).get(key));

Map.prototype.get = () => "patched";
Array.prototype[Symbol.iterator] = function* () {
  yield "patched";
};
print(map.get(2));
print(new SafeMap().size);
const listed = [];
for (const item of new SafeArrayIterator([1, 2, 3])) listed[listed.length] = item;
print(listed.join());
let characters = "";
for (const character of new SafeStringIterator("a\u{1f600}b")) characters += `${character.codePointAt(0)};`;
print(characters);

print(uncurryThis(String.prototype.slice)("abcdef", 1, 3));

const later = value => new Promise(resolve => resolve(value));
SafePromiseAllReturnVoid([later(1), 2], value => print(`mapped ${typeof value}`)).then(value => print(`void ${value}`));
SafePromiseAllReturnArrayLike([later(1), later(2)], async value => (await value) * 2).then(values =>
  print(`array ${values[0]} ${values[1]} ${Object.getPrototypeOf(values)}`),
);
SafePromiseAllReturnVoid([Promise.reject(new RangeError("no"))]).catch(error => print(`rejected ${error}`));
SafePromiseAllReturnVoid([]).then(value => print(`empty ${value}`));
