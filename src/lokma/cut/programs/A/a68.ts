const server = Bun.serve({ hostname: "127.0.0.1", port: 0, fetch: () => new Response("yes"), rejectUnauthorized: false } as any);
console.log(server.url.protocol);
process.exit(0);
