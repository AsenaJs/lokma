import { DatabaseSync } from "node:sqlite"; const d = new DatabaseSync(":memory:"); d.function("f", x => x + "!"); d.exec("create table t(a); insert into t values ('q')");
console.log(d.prepare("select f(a) z from t").get(), d.prepare("select ? as a").expandedSQL ?? ""); try { d.exec("x"); } catch (e) { console.log(e.code, e.message); } d.close();
