const png = Buffer.from("iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg==", "base64");
const I = Bun.Image; const i = new I(png); console.log((await i.resize(2, 2).webp().bytes()).length > 0, (await new I(png).jpeg().bytes()).length > 0);
try { await new I(Buffer.from("x")).png().bytes(); } catch (e) { console.log(e.name, e.message); }
