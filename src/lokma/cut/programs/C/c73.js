const constants = process.binding("constants"); console.log(Object.keys(constants).sort().join(), typeof constants.zlib.Z_BEST_SPEED, constants.fs.O_RDONLY);
