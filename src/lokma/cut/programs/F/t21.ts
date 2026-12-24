const at = process.env.AT!;
const show = async (name: string, start: () => Promise<unknown>) => console.log(name, await start().catch(error => `${error.name} ${error.code}`));
await show("stopped", async () => {
  const stop = new AbortController();
  const response = await fetch(at + "/slow", { signal: stop.signal });
  setTimeout(() => stop.abort(), 10);
  return response.text();
});
await show("left", async () => {
  const response = await fetch(at + "/slow");
  const reader = response.body!.getReader();
  await reader.read();
  await reader.cancel();
  return response.bodyUsed;
});
await show("paused", async () => {
  let size = 0;
  for await (const part of (await fetch(at + "/large")).body!) {
    if (!size) await Bun.sleep(30);
    size += part.length;
  }
  return size;
});
await show("blob", async () => (await (await fetch(at + "/large")).blob()).size);
await show("streamed blob", async () => {
  const response = await fetch(at + "/large");
  response.body;
  const blob = await response.blob();
  return [blob.size, blob.type];
});
await show("broken", async () => (await fetch(at + "/cut")).text());
await show("gzip", async () => (await fetch(at + "/gzip")).text());
await show("bad", async () => (await fetch(at + "/bad")).text());
await show("refused", () => fetch("http://127.0.0.1:1/"));
await show("body", async () => (await fetch(at, { method: "POST", body: new ReadableStream({ start(it) { it.enqueue(new Uint8Array(9)); it.close(); } }) })).text());
await show("both", async () => {
  const [left, right] = (await fetch(at + "/large")).body!.tee();
  return Promise.all([new Response(left).text(), new Response(right).text()].map(async it => (await it).length));
});
process.exit(0);
