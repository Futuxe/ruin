// Use a small native parent to avoid including the Python harness's RSS at fork.
#define _DEFAULT_SOURCE
#include <stdio.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    pid_t pid = fork();
    if (pid == -1) return 2;
    if (!pid) {
        execv(argv[1], argv + 1);
        _exit(127);
    }
    int status;
    struct rusage usage;
    if (wait4(pid, &status, 0, &usage) != pid || !WIFEXITED(status) || WEXITSTATUS(status)) return 3;
    long kib = usage.ru_maxrss;
#ifdef __APPLE__
    kib /= 1024;
#endif
    fprintf(stderr, "%ld\n", kib);
    return 0;
}
