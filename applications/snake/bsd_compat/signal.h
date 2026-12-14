#ifndef _BSD_SIGNAL_H
#define _BSD_SIGNAL_H

#ifndef SIGINT
#define SIGINT 2
#endif
#ifndef SIGQUIT
#define SIGQUIT 3
#endif
#ifndef SIGALRM
#define SIGALRM 14
#endif

typedef void (*bsd_sighandler_t)(int);
static inline bsd_sighandler_t signal(int sig, bsd_sighandler_t fn) {
    (void)sig;
    return fn;
}

#endif
