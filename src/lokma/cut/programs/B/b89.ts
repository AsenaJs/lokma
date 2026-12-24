const names: string[] = JSON.parse(
  atob(
  "WyJhYm9ydC1jb250cm9sbGVyIiwgImJ1biIsICJidW46ZmZpIiwgImJ1bjpqc2MiLCAiYnVuOnNxbGl0ZSIsICJidW46dGVzdCIsICJidW46dG" +
  "VzdC92aXRlc3QiLCAiaXNvbW9ycGhpYy1mZXRjaCIsICJub2RlLWZldGNoIiwgIm5vZGU6X2h0dHBfYWdlbnQiLCAibm9kZTpfaHR0cF9jbGll" +
  "bnQiLCAibm9kZTpfaHR0cF9jb21tb24iLCAibm9kZTpfaHR0cF9pbmNvbWluZyIsICJub2RlOl9odHRwX291dGdvaW5nIiwgIm5vZGU6X2h0dH" +
  "Bfc2VydmVyIiwgIm5vZGU6X3N0cmVhbV9kdXBsZXgiLCAibm9kZTpfc3RyZWFtX3Bhc3N0aHJvdWdoIiwgIm5vZGU6X3N0cmVhbV9yZWFkYWJs" +
  "ZSIsICJub2RlOl9zdHJlYW1fdHJhbnNmb3JtIiwgIm5vZGU6X3N0cmVhbV93cmFwIiwgIm5vZGU6X3N0cmVhbV93cml0YWJsZSIsICJub2RlOl" +
  "90bHNfY29tbW9uIiwgIm5vZGU6X3Rsc193cmFwIiwgIm5vZGU6YXNzZXJ0IiwgIm5vZGU6YXNzZXJ0L3N0cmljdCIsICJub2RlOmFzeW5jX2hv" +
  "b2tzIiwgIm5vZGU6YnVmZmVyIiwgIm5vZGU6Y2hpbGRfcHJvY2VzcyIsICJub2RlOmNsdXN0ZXIiLCAibm9kZTpjb25zb2xlIiwgIm5vZGU6Y2" +
  "9uc3RhbnRzIiwgIm5vZGU6Y3J5cHRvIiwgIm5vZGU6ZGdyYW0iLCAibm9kZTpkaWFnbm9zdGljc19jaGFubmVsIiwgIm5vZGU6ZG5zIiwgIm5v" +
  "ZGU6ZG5zL3Byb21pc2VzIiwgIm5vZGU6ZG9tYWluIiwgIm5vZGU6ZXZlbnRzIiwgIm5vZGU6ZnMiLCAibm9kZTpmcy9wcm9taXNlcyIsICJub2" +
  "RlOmh0dHAiLCAibm9kZTpodHRwMiIsICJub2RlOmh0dHBzIiwgIm5vZGU6aW5zcGVjdG9yIiwgIm5vZGU6aW5zcGVjdG9yL3Byb21pc2VzIiwg" +
  "Im5vZGU6bW9kdWxlIiwgIm5vZGU6bmV0IiwgIm5vZGU6b3MiLCAibm9kZTpwYXRoIiwgIm5vZGU6cGF0aC9wb3NpeCIsICJub2RlOnBhdGgvd2" +
  "luMzIiLCAibm9kZTpwZXJmX2hvb2tzIiwgIm5vZGU6cHJvY2VzcyIsICJub2RlOnB1bnljb2RlIiwgIm5vZGU6cXVlcnlzdHJpbmciLCAibm9k" +
  "ZTpxdWljIiwgIm5vZGU6cmVhZGxpbmUiLCAibm9kZTpyZWFkbGluZS9wcm9taXNlcyIsICJub2RlOnJlcGwiLCAibm9kZTpzcWxpdGUiLCAibm" +
  "9kZTpzdHJlYW0iLCAibm9kZTpzdHJlYW0vY29uc3VtZXJzIiwgIm5vZGU6c3RyZWFtL3Byb21pc2VzIiwgIm5vZGU6c3RyZWFtL3dlYiIsICJu" +
  "b2RlOnN0cmluZ19kZWNvZGVyIiwgIm5vZGU6dGVzdCIsICJub2RlOnRpbWVycyIsICJub2RlOnRpbWVycy9wcm9taXNlcyIsICJub2RlOnRscy" +
  "IsICJub2RlOnRyYWNlX2V2ZW50cyIsICJub2RlOnR0eSIsICJub2RlOnVybCIsICJub2RlOnV0aWwiLCAibm9kZTp1dGlsL3R5cGVzIiwgIm5v" +
  "ZGU6djgiLCAibm9kZTp2bSIsICJub2RlOndhc2kiLCAibm9kZTp3b3JrZXJfdGhyZWFkcyIsICJub2RlOnpsaWIiLCAidW5kaWNpIiwgInV0Zi" +
  "04LXZhbGlkYXRlIiwgIndzIl0=",
  ),
);
let good = 0;
for (const name of names)
  try {
    await import(name);
    good++;
  } catch (error: any) {
    const way = name.startsWith("bun" + ":te" + "st") ? "--no-cut" : `--keep=${name}`;
    if (error.message.endsWith(` To keep it, build with ${way}`)) good++;
    else console.log(name, error.message);
  }
console.log(good, "of", names.length);
process.exit(0);
