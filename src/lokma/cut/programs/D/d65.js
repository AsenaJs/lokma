for (const m of [process.argv[2], process.argv[3]]) try { console.log(m, "iI"[m]()); } catch (e) { console.log(m, e.message); }
