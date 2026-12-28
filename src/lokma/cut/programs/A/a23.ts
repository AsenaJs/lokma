const text = await (await fetch(`${process.env.AT}/br`)).text();
console.log(text.length, text.slice(0, 18));
