const { s3: store } = Bun;
for await (const part of store.file("a").stream()) console.log(part.length);
