import { sql } from "bun"; try { const c = await sql.connect(); console.log("connected", typeof c); } catch (e) { console.log(e.name, e.code, e.message); } process.exit(0);
