const png = Buffer.from("iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg==", "base64");
const f = new Blob([png], { type: "image/png" });
console.log(typeof f.image, typeof Bun.file("x.png").image);
if (f.image) { const m = await f.image().metadata(); console.log(m); }
