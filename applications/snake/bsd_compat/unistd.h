#ifndef _BSD_UNISTD_H
#define _BSD_UNISTD_H

#include <stdint.h>
uint32_t ipo_game_millis(void);

static inline int getgid(void) { return 0; }
static inline int setregid(int r, int e) { (void)r; (void)e; return 0; }
static inline int getpid(void) { return (int)(ipo_game_millis() ^ 0x1980u); }
static inline unsigned alarm(unsigned s) { (void)s; return 0; }

#endif
