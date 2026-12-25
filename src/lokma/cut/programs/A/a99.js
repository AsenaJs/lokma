const server = Bun.serve({ port: 0, fetch: () => new Response("up") });
try {
  server.reload({ onNodeHTTPRequest() {}, ...JSON.parse(process.env.GIVEN) });
  console.log("again");
} catch (error) {
  console.log(error.message);
}
server.stop(true);
