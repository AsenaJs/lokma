const text = await (await fetch(`${process.env.AT}/zstd`)).text();
console.log(text.length, text.slice(0, 18));
