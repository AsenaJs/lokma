const { ONE: cert, TWO: key } = process.env as Record<string, string>;
const server = Bun.serve({ port: 0, tls: [{ cert, key, serverName: "one.it" }, { cert, key, serverName: "two.it" }], fetch: request => new Response(new URL(request.url).protocol + server.protocol) } as any);
const ask = async (serverName: string) => (await fetch(`https://127.0.0.1:${server.port}`, { keepalive: false, tls: { rejectUnauthorized: false, serverName } } as any)).text();
console.log(await ask("one.it"), await ask("two.it"));
server.reload({ fetch: () => new Response("again"), tls: { cert, key } } as any);
console.log(await ask("one.it"), server.url.protocol);
await server.stop(true);
