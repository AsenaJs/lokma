for (const u of process.argv.slice(2)) try { const r = await fetch(u); console.log(r.status, await r.text()); } catch (e) { console.log(e.name, e.code, e.message); }
