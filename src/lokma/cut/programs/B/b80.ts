Bun.plugin({ name: "one", setup() {} });
const both: any[] = [{ app: {} }, { routes: { "/x/*": { dir: "./_none", style: "nextjs-pages" } } }];
for (const more of both) {
  try {
    const server = Bun.serve({ port: 0, development: true, fetch: () => new Response("f"), ...more });
    console.log("started");
    server.stop(true);
  } catch (error: any) {
    console.log("caught", error.message);
  }
}
