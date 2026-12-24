console.log(new Date(0).toLocaleString(), new Date(0).toLocaleDateString(), (1234.5).toLocaleString(), [1234.5, new Date(0)].toLocaleString(), 12345678901234567890n.toLocaleString());
console.log(["z", "ä", "a", "ö", "I", "ı", "i", "ç", "c"].sort((a, b) => a.localeCompare(b)));
console.log(Intl.DateTimeFormat().resolvedOptions().locale, new Intl.NumberFormat().format(1234.5), "i".toLocaleUpperCase(), navigator.language);
