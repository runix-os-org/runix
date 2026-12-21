10 REM Paintball: a bouncing ball and drawing with the mouse.
20 REM Run it in a window: win basic, then LOAD "/docs/basic/paintball.bas" and RUN
30 GCLS 0
40 X = 40: Y = 30: DX = 3: DY = 2: C = 1
50 TEXT 4, 2, "Click to paint, Esc - stop", 15
60 CIRCLE X, Y, 6, 0, 1
70 X = X + DX: Y = Y + DY
80 IF X < 8 OR X > WIDTH - 8 THEN DX = -DX: SOUND 600, 20
90 IF Y < 16 OR Y > HEIGHT - 8 THEN DY = -DY: SOUND 400, 20
100 C = C + 1: IF C > 230 THEN C = 16
110 CIRCLE X, Y, 6, C, 1
120 B = MOUSEB
130 IF B = 1 THEN CIRCLE MOUSEX, MOUSEY, 4, RGB(255, 220, 40), 1
140 IF B = 2 THEN LINE 0, MOUSEY, WIDTH, MOUSEY, RGB(80, 200, 255)
150 SLEEP 30
160 GOTO 60
