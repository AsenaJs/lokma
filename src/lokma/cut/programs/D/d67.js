console.log("%c hi %c there", "color: red; background: #fff", "color: rgb(1,2,3)");
console.log(Bun.stringWidth("a漢字👩‍👩‍👧"), Bun.stripANSI("\x1b[31mx\x1b[0m"), Bun.wrapAnsi("hello world", 5), Bun.escapeHTML("<a>"));
console.log(Bun.markdown ? Object.keys(Bun.markdown) : 0);
