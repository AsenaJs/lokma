import db from "./t.db" with { type: "sqlite", embed: "true" };
console.log(db.query("select * from t").all());
