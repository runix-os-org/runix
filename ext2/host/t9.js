const big = []; for (let i = 0; i < 100000; i++) big.push({i, s: "x" + i}); console.log(big.length, big[99999].s);
