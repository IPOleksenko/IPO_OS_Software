#ifndef _BSD_CURSES_H
#define _BSD_CURSES_H

#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdarg.h>

#ifndef BUFSIZ
#define BUFSIZ 1024
#endif
static inline void ipo_worm_setbuf(void *f, char *b) { (void)f; (void)b; }
#ifndef setbuf
#define setbuf(f, b) ipo_worm_setbuf((f), (b))
#endif
static inline int ipo_worm_setregid(int r, int e) { (void)r; (void)e; return 0; }
#define setregid(r, e) ipo_worm_setregid((r), (e))
#define alarm(s) ((unsigned)0)

#define COLS  46
#define LINES 21

#define TRUE  1
#define FALSE 0
#define ERR   (-1)

#define KEY_DOWN  0402
#define KEY_UP    0403
#define KEY_LEFT  0404
#define KEY_RIGHT 0405

typedef struct ipo_curses_win {
    int w, h;
    int off_x, off_y;
    int cur_x, cur_y;
    char *cells;
} WINDOW;

extern WINDOW *stdscr;

WINDOW *initscr(void);
void endwin(void);
int cbreak(void);
int noecho(void);
int keypad(WINDOW *win, int bf);
int baudrate(void);
int clear(void);
int refresh(void);
WINDOW *newwin(int nlines, int ncols, int begin_y, int begin_x);
int box(WINDOW *win, int verch, int horch);
int scrollok(WINDOW *win, int bf);
int wmove(WINDOW *win, int y, int x);
int waddch(WINDOW *win, int ch);
int winch(WINDOW *win);
int wprintw(WINDOW *win, const char *fmt, ...);
int wrefresh(WINDOW *win);
int touchwin(WINDOW *win);
int getch(void);

int ipo_worm_printf(const char *fmt, ...);
void ipo_worm_exit(int code) __attribute__((__noreturn__));

#endif
