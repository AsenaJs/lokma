const server = Bun.serve({ port: 0, fetch: () => new Response("up") });
for (const given of JSON.parse(process.env.GIVEN))
  try {
    server.reload({ onNodeHTTPRequest() {}, ...given });
    console.log("again");
  } catch (error) {
    console.log(error.message);
  }
server.stop(true);
