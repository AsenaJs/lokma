const name = ["node", "dns"].join(":");
import(name).catch(() => {});
setTimeout(() => console.log("done"), 20);
