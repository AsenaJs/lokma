const address = URL.createObjectURL(new Blob(["text"]));
console.log(await (await fetch(address)).text());
