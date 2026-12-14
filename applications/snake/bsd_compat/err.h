#ifndef _BSD_ERR_H
#define _BSD_ERR_H

void ipo_worm_exit(int code) __attribute__((__noreturn__));
#define err(eval, fmt, ...)  ipo_worm_exit(eval)
#define errx(eval, fmt, ...) ipo_worm_exit(eval)

#endif
