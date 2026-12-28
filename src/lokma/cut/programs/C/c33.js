console.log(process.send({ up: 1 }, null), process.send({ up: 2 }, undefined));
process.send({ up: 3 }, () => process.disconnect());
