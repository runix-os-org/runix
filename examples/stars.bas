10 REM Graphics: run in a window - in Terminal type: win basic stars.bas
20 IF WIDTH = 0 THEN PRINT "Run me in a window: win basic /docs/basic/stars.bas": END
30 BOX 0, 0, WIDTH, HEIGHT, 1
40 FOR I = 1 TO 150
50 PSET RND(WIDTH), RND(HEIGHT), 14 + RND(2)
60 NEXT I
70 X = 10: DX = 3
80 WHILE INKEY = 0
90 BOX X, 100, 20, 10, 1
100 X = X + DX
110 IF X > WIDTH - 24 OR X < 2 THEN DX = -DX
120 BOX X, 100, 20, 10, 12
130 TEXT 90, 10, "BASIC graphics!", 15
140 SLEEP 30
150 WEND
