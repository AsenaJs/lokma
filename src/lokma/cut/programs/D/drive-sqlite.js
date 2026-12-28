import { run } from "./run.js";
run({ env: { DATABASE_URL: "sqlite::memory:" } });
