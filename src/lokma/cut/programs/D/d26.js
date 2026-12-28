const Q = import.meta.require("bun:sqlite"); console.log(new Q.Database(":memory:").query("select 1 a").all());
