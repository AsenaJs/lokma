const names = Object.getOwnPropertyNames(String.prototype), chain = {};
for (const k of names) if (typeof ""[k] === "function") chain[k] = (s, ...a) => s[k](...a);
console.log(names.length, chain.at("abc", 1), chain.slice("abc", 1));
class Str extends String {} ; console.log(new Str("ab").at(0), Object.keys(Object.getOwnPropertyDescriptors(String.prototype)).length);
