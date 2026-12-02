#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int has_arg(int argc, char **argv, const char *a, const char *b) {
    for (int i = 1; i < argc; i++) {
        if (!argv[i]) continue;
        if (a && strcmp(argv[i], a) == 0) return 1;
        if (b && strcmp(argv[i], b) == 0) return 1;
    }
    return 0;
}

int main(int argc, char **argv) {
    if (argc == 2 && (strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0)) {
        printf("Usage: firefox [url-or-options...]\n");
        printf("Launches Mozilla Firefox (/applications/ff/firefox) in single-process 64-bit mode.\n");
        return 0;
    }

    const char *ff_bin = "/applications/ff/firefox";
    if (access(ff_bin, F_OK) != 0) {
        printf("firefox: '%s' not found on disk.\n", ff_bin);
        return 1;
    }

    int add_no_remote = !has_arg(argc, argv, "--no-remote", "-no-remote");
    int add_profile   = !has_arg(argc, argv, "--profile", "-profile");

    int max_args = 1 + (add_no_remote ? 1 : 0) + (add_profile ? 2 : 0) + (argc > 1 ? argc - 1 : 0) + 1;
    char **child_argv = (char **)malloc((size_t)max_args * sizeof(char *));
    if (!child_argv) {
        printf("firefox: out of memory\n");
        return 1;
    }

    int idx = 0;
    child_argv[idx++] = (char *)ff_bin;
    if (add_no_remote) {
        child_argv[idx++] = "--no-remote";
    }
    if (add_profile) {
        child_argv[idx++] = "--profile";
        child_argv[idx++] = "/tmp/ff_prof";
    }
    for (int i = 1; i < argc; i++) {
        child_argv[idx++] = argv[i];
    }
    child_argv[idx] = NULL;

    execv(ff_bin, child_argv);
    free(child_argv);
    printf("firefox: failed to execute '%s' (requires 64-bit CPU + posix.kmd + elf64_loader)\n", ff_bin);
    return 1;
}
