const server = Bun.serve({ port: 0, fetch: () => new Response(), clientRenegotiationWindow: 5 } as any); console.log(server.url.protocol); server.stop(true);
