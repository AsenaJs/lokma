async function show(source) {
  for await (const line of source) console.log("line", line);
}
await show(console);
