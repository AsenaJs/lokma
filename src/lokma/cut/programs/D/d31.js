import db from "./t.db" with { type: "sqlite" };
console.log(db.query("select * from t").all());
