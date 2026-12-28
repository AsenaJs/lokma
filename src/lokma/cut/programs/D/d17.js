const { NumberFormat } = globalThis["Intl"]; const list = []; list.push("it"); console.log(NumberFormat(list).format(12345.5));
