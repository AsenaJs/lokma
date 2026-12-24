const more: any = { minVersion: "TLSv1.2" };
const server = Bun.serve({ hostname: "127.0.0.1", port: 0, fetch: () => new Response("yes"), ...more });
console.log(server.url.protocol);
process.exit(0);
