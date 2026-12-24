import { Resolver } from "node:dns";
const resolver = new Resolver();
resolver.setServers(["127.0.0.1:1"]);
resolver.resolve4("x.invalid", () => {});
try { resolver.setServers(["127.0.0.1:2"]); } catch (error) { console.log(error.name, error.code, error.message); }
process.exit(0);
