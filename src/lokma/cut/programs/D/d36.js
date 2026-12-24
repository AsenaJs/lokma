import { YAML, XML } from "bun"; const { TOML } = require("bun");
console.log(YAML.parse("a: [1, x]\nd: 2001-01-01"), XML.parse("<a b='1'>x</a>"), TOML.parse("a = 1"), Bun.JSON5.parse("{a:1,}"), Bun.JSONC.parse("{/*x*/\"a\":1}"), YAML.stringify({ a: [1] }), Bun.JSON5.stringify({ a: 1 }));
