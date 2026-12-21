10 REM Guess the number
20 S = RND(100) + 1
30 T = 0
40 PRINT "I thought of a number 1..100"
50 INPUT "Your guess"; G
60 T = T + 1
70 IF G < S THEN PRINT "Bigger!": GOTO 50
80 IF G > S THEN PRINT "Smaller!": GOTO 50
90 PRINT "Right! Tries: "; T
100 BEEP 880, 200
