const copy = structuredClone({ x: /x/g, at: new Date(0), error: new TypeError("t"), bytes: new Uint8Array(2), blob: new Blob(["a"]) });
console.log(copy.x, copy.at, copy.error.name, copy.bytes, copy.blob.size);
