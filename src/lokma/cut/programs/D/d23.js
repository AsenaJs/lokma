import { SQL } from "bun";
const db = new SQL("sqlite://:memory:");
await db`create table t(a text)`; await db`insert into t ${db([{ a: "x" }, { a: "ğ" }])}`;
console.log(await db`select * from t`); await db.close();
