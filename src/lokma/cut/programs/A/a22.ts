const text = await (await fetch(`${process.env.AT}/gzip`)).text();
console.log(text.length, text.slice(0, 18));
