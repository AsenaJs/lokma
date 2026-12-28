import v8 from "node:v8";
console.log(v8.deserialize(v8.serialize({ a: new Map([[1, /x/g]]) })));
