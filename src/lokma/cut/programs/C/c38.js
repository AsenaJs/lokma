const names = ["log", "warn", "table"];
const logger = Object.fromEntries(names.map(name => [name, console[name].bind(console)]));
logger.table([{ a: 1 }]);
