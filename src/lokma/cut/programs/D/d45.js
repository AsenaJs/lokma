console.log("a,b,c".split(","), "a.b".replace(".", "x"), "abab".replaceAll("ab", "-"), "abc".startsWith("a"), "abc".endsWith("c"), "ab".normalize("NFD"), "ß".toUpperCase(), "  a ".trim());
console.log(JSON.stringify({ a: [1, "x"], d: new Date(0) }), JSON.parse('{"a":1}'));
console.log(new URL("https://user@ex.com:8080/a b?x=1#h").href, [...new Headers({ "X-A": " b ", accept: "a, b" })]);
console.log(new Date(0).toString(), String(new Date(1e12)), new Date(0).toTimeString(), Date.parse("Thu, 01 Jan 1970 00:00:00 GMT"));
console.log([3, 1, 2].sort(), ["b", "a", "ä"].sort(), typeof structuredClone, 1234.5.toFixed(2), 1e21, -0);
