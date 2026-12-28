performance.mark("a", { detail: { x: [1] } });
console.log(performance.getEntriesByName("a")[0].detail);
