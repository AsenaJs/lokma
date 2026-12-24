process.on("message", m => { console.log("child got", m); process.send({ ok: 1 }); process.disconnect(); });
