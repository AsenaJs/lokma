class F extends Intl.NumberFormat { constructor(l) { super(l, { minimumFractionDigits: 1 }); } } console.log(new F("de").format(1234.5));
