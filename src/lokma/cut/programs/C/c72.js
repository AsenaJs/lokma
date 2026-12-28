const wanted = JSON.parse('{"node:dns":"lookup","node:tty":"isatty"}');
for (const [name, member] of Object.entries(wanted)) console.log(name, typeof process.getBuiltinModule(name)[member]);
