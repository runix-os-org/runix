const big = []; for (let i = 0; i < 20000; i++) big.push({i, s: "x" + i}); console.log(big.length, big[19999].s);
