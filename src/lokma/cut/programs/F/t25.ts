for (const stdin of [new Blob(["from a blob"]), Buffer.from("from a buffer"), new Response("from a response"), "l".repeat(200_000)] as any[]) {
  const child = Bun.spawn(["cat"], { stdin: typeof stdin === "string" ? Buffer.from(stdin) : stdin });
  console.log((await new Response(child.stdout).text()).slice(0, 20), await child.exited);
}
