const [m, a] = process.argv.slice(2); try { console.log("abc"[m](a)); } catch (e) { console.log("caught", e.message); }
