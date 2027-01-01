// Use a small native parent to avoid including the Python harness's RSS at fork.
#define _DEFAULT_SOURCE
#include <stdio.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#include <time.h>

int main(int argc, char **argv) {
    if (argc < 2) return 2;
#ifdef RJ_APP_METRICS
    struct timespec begin, end;
    if (clock_gettime(CLOCK_MONOTONIC, &begin)) return 3;
#endif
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
#ifdef RJ_APP_METRICS
    if (clock_gettime(CLOCK_MONOTONIC, &end)) return 3;
    double wall = (end.tv_sec - begin.tv_sec) * 1000.0 + (end.tv_nsec - begin.tv_nsec) / 1e6;
    double cpu = (usage.ru_utime.tv_sec + usage.ru_stime.tv_sec) * 1000.0
               + (usage.ru_utime.tv_usec + usage.ru_stime.tv_usec) / 1e3;
    fprintf(stderr, "%.6f %.3f %ld\n", wall, cpu, kib);
#else
    fprintf(stderr, "%ld\n", kib);
#endif
    return 0;
}
