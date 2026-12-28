const f = new Function("a", "b", "return a.localeCompare(b)"); console.log(f("a", "B"), new Function("return (1234.5).toLocaleString()")(), (0, eval)("'abc'.match('b').index"));
