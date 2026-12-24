const y = await import("./cfg.yaml"), x = await import("./cfg.xml"), j = require("./cfg.json5"), t = require("./cfg.toml"), l = await import("./cfg.txt", { with: { type: "text" } });
console.log(y.default, x.default, j, t.a, l.default, (await import("./cfg.json", { with: { type: "json" } })).default);
