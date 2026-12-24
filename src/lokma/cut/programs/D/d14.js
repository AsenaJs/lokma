console.log([1234.5, new Date(0)].toLocaleString("de"), ["ä", "z"].sort(new Intl.Collator(["sv"]).compare));
