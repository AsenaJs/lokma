try {
  Bun.serve({ hostname: "127.0.0.1", port: 0, fetch: () => new Response("no"), ca: "x" } as any);
  console.log("serves");
} catch (error: any) {
  console.log(error.name, error.code ?? error.message);
}
process.exit(0);
