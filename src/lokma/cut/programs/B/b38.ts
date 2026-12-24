const name = [..."tneilC3S"].reverse().join("");
console.log(new Bun[name]({ accessKeyId: "a", secretAccessKey: "b", bucket: "c" }).presign("k").startsWith("http"));
