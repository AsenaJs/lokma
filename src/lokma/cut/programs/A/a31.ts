import { RedisClient } from "bun";
const client = new RedisClient("redis://127.0.0.1:1", { autoReconnect: false });
try {
  await client.get("a");
} catch (error: any) {
  console.log(error.code);
}
process.exit(0);
