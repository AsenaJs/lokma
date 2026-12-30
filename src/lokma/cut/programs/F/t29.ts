const show = async (name: string, start: () => unknown) => {
  try {
    console.log(name, await start());
  } catch (error: any) {
    console.log(name, error.name, error.code);
  }
};
for (const endpoint of [process.env.NOWHERE, process.env.RUBBISH, process.env.EMPTY]) {
  const store = new Bun.S3Client({ endpoint, accessKeyId: "a", secretAccessKey: "b", bucket: "c", retry: 0 } as any);
  const file = store.file("k");
  await show("text", () => file.text());
  await show("bytes", () => file.slice(0, 3).bytes());
  await show("json", () => file.json());
  await show("stream", async () => (await Array.fromAsync(file.stream())).length);
  await show("size", () => store.size("k"));
  await show("exists", () => file.exists());
  await show("write", () => file.write("x"));
  await show("writer", async () => {
    const writer = file.writer();
    writer.write("y");
    return writer.end();
  });
  await show("unlink", () => file.unlink());
  await show("list", () => store.list());
  await show("response", async () => new Response(file).status);
}
console.log(new Bun.S3Client({ endpoint: "http://x", accessKeyId: "a", secretAccessKey: "b", bucket: "c" }).presign("k").startsWith("http://x/c/k?"));
process.exit(0);
