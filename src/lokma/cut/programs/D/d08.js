const a = ["fr"]; const { toLocaleString: t } = Number.prototype; console.log(t.apply(1234.5, a));
