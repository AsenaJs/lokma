const { s3 } = Bun;
console.log(await s3.file("a").text());
