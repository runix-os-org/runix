/* Терминал (Runix 2.8): "сырой" режим для экранных программ (редакторы) */
#ifndef _TERMIOS_H
#define _TERMIOS_H
typedef unsigned tcflag_t; typedef unsigned char cc_t; typedef unsigned speed_t;
#define NCCS 32
struct termios { tcflag_t c_iflag, c_oflag, c_cflag, c_lflag; cc_t c_line; cc_t c_cc[NCCS]; speed_t c_ispeed, c_ospeed; };
#define VINTR 0
#define VQUIT 1
#define VERASE 2
#define VKILL 3
#define VEOF 4
#define VTIME 5
#define VMIN 6
#define BRKINT 0000002
#define ICRNL 0000400
#define INPCK 0000020
#define ISTRIP 0000040
#define IXON 0002000
#define OPOST 0000001
#define CS8 0000060
#define ECHO 0000010
#define ICANON 0000002
#define IEXTEN 0100000
#define ISIG 0000001
#define TCSANOW 0
#define TCSADRAIN 1
#define TCSAFLUSH 2
int tcgetattr(int fd, struct termios *t);
int tcsetattr(int fd, int act, const struct termios *t);
void cfmakeraw(struct termios *t);
#endif
