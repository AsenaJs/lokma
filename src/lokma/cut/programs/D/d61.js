console.log(new Uint32Array([1234, 5]).toLocaleString(), [12345].toLocaleString("de"), { toLocaleString: () => "own" }.toLocaleString(), `${[1.5]}`, new Date(NaN).toLocaleString());
