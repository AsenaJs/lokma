require("node:path");
this.port = Number(process.env.PORT);
this.fetch = () => new Response("up");
