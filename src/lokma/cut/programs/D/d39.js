for (const n of ["yaml", "json5", "toml", "json"]) try { console.log(n, (await import(`./cfg.${n}`)).default); } catch (e) { console.log(n, e.name, e.code); }
