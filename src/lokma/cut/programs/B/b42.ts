const server = Bun.serve({
  hostname: "127.0.0.1",
  port: 0,
  development: { hmr: true, console: true },
  routes: { "/a": new Response("a"), "/b": { GET: () => new Response("b") } },
  fetch: () => new Response("c"),
});
for (const path of ["a", "b", "c"]) console.log(await (await fetch(server.url + path)).text());
server.reload({ fetch: () => new Response("d") });
console.log(await (await fetch(server.url + "z")).text());
server.stop(true);
