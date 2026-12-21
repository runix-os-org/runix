const big = []; for (let i = 0; i < 200000; i++) big.push({i, s: "x" + i}); console.log(big.length, big[199999].s);
