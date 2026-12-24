import { sql } from "bun";
try { console.log(await sql`select 1`); } catch (e) { console.log(e.name, e.code, e.message); }
