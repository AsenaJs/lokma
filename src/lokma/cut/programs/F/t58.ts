const server = Bun.serve({ port: 0, fetch: () => new Response(), clientRenegotiationLimit: 2 } as any); console.log(server.url.protocol); server.stop(true);
