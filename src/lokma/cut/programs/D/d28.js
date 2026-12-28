import { Database } from "bun:sqlite"; const d = new Database(":memory:");
d.run("create table t(a text collate nocase, b)"); const t = d.transaction(x => { for (const y of x) d.prepare("insert into t values ($a, ?2)").run({ $a: y }, 1); }); try { t(["b", "Ä"]); } catch (e) { console.log(e.name, e.message); }
d.run("insert into t values ('b',1),('A','2020-01-01')"); console.log(d.query("select a, upper(a) u, strftime('%Y', b) y, json_object('a', a) j from t where a like '%B' or a glob 'A*' order by a").all(), d.serialize().length > 0);
try { d.query("selec").all(); } catch (e) { console.log(e.name, e.message); } try { d.query("select 'a' regexp 'b'").all(); } catch (e) { console.log(e.message); }
