const server = Bun.serve({ port: 0, fetch: () => new Response(), requestCert: true } as any); console.log(server.url.protocol); server.stop(true);
