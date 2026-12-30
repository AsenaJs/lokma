new Worker(process.argv[2]).onmessage = event => console.log(event.data);
