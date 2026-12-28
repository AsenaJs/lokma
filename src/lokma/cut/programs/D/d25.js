const m = process.getBuiltinModule("node:sqlite"); const d = new m.DatabaseSync(":memory:"); console.log(d.prepare("select 1 as a, 'x' like 'X' b").all());
