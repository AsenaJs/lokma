const date = new Date(Date.UTC(2024, 4, 6, 7, 8, 9));
console.log((1234567.891).toLocaleString(), date.toLocaleDateString(undefined, { timeZone: "UTC" }));
console.log(new Intl.NumberFormat().resolvedOptions().locale, ["b", "ä", "a", "z"].sort((a, b) => a.localeCompare(b)).join());
