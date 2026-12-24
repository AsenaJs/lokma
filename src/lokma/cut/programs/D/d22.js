import { redis } from "bun"; try { console.log(await redis.ping()); } catch (e) { console.log(e.name, e.code, e.message); } process.exit(0);
