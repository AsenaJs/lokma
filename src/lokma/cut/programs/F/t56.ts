const server = Bun.serve({ port: 0, fetch: () => new Response(), sigalgs: "ecdsa_secp256r1_sha256" } as any); console.log(server.url.protocol); server.stop(true);
