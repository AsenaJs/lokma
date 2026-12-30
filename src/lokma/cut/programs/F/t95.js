const upper = (...all) => "istanbul".toLocaleUpperCase(...all);
console.log(upper("tr"), upper("en"));
const known = function () {
  return Intl.NumberFormat.supportedLocalesOf.apply(null, arguments);
};
console.log(known(["de", "en"]));
