#include "ruin.hpp"
#include <cerrno>
#include <cstring>
#include <cstdlib>

#ifdef _WIN32
#include <process.h>
#include <io.h>
#include <fcntl.h>
#include <sys/stat.h>
#else
#include <spawn.h>
#include <unistd.h>
#include <sys/wait.h>
#include <fcntl.h>
extern char **environ;
#endif

namespace rj {
vector<string> backend_args(bool size, bool speed) {
    const char *cc = std::getenv("CC");
#ifdef _WIN32
    const char *fallback = "gcc";
#else
    const char *fallback = "cc";
#endif
    vector<string> args{cc && *cc ? cc : fallback, "-std=c11", size ? "-Os" : speed ? "-O3" : "-O2"};
    if (speed) args.push_back("-DRJ_SPEED=1");
    if (size) {
#if defined(__APPLE__)
        args.push_back("-Wl,-x");
#elif defined(_WIN32) || defined(__linux__)
        args.push_back("-s");
#endif
    }
    return args;
}

void restrict_temp(const fs::path &path) {
#ifndef _WIN32
    fs::permissions(path, fs::perms::owner_all);
#else
    (void)path;
#endif
}

#ifdef _WIN32
string suffix() { return ".exe"; }

// The Microsoft CRT concatenates spawn arguments. Preserve quotes and any
// backslashes immediately preceding a quote or the end of the argument.
static string quote(const string &s) {
    string out = "\"";
    size_t slashes = 0;
    for (char c : s) {
        if (c == '\\') { ++slashes; continue; }
        out.append(c == '"' ? slashes * 2 + 1 : slashes, '\\');
        out += c;
        slashes = 0;
    }
    return out + string(2 * slashes, '\\') + '"';
}

int launch(const vector<string> &args, const fs::path &log) {
    vector<string> quoted;
    for (const auto &s : args) quoted.push_back(quote(s));
    vector<const char *> argv;
    for (const auto &s : quoted) argv.push_back(s.c_str());
    argv.push_back(nullptr);
    int saved = -1;
    if (!log.empty()) {
        int fd = _wopen(log.c_str(), _O_WRONLY | _O_CREAT | _O_TRUNC, _S_IREAD | _S_IWRITE);
        if (fd < 0 || (saved = _dup(2)) < 0 || _dup2(fd, 2) != 0)
            throw std::runtime_error("cannot capture compiler diagnostics");
        _close(fd);
    }
    auto rc = _spawnvp(_P_WAIT, args[0].c_str(), argv.data());
    int error = errno;
    if (saved >= 0) { _dup2(saved, 2); _close(saved); }
    if (rc == -1) throw std::runtime_error(args[0] + ": " + std::strerror(error));
    return static_cast<int>(rc);
}
#else
string suffix() { return ""; }
int launch(const vector<string> &args, const fs::path &log) {
    vector<char *> argv;
    for (auto &a : args) argv.push_back(const_cast<char *>(a.c_str()));
    argv.push_back(nullptr);
    posix_spawn_file_actions_t actions;
    int rc = posix_spawn_file_actions_init(&actions);
    if (rc) throw std::runtime_error(std::strerror(rc));
    if (!log.empty())
        rc = posix_spawn_file_actions_addopen(&actions, 2, log.c_str(),
                                              O_WRONLY | O_CREAT | O_TRUNC, 0600);
    pid_t pid;
    if (!rc) rc = posix_spawnp(&pid, argv[0], &actions, nullptr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&actions);
    if (rc) throw std::runtime_error(args[0] + ": " + std::strerror(rc));
    int status;
    while (waitpid(pid, &status, 0) == -1)
        if (errno != EINTR) throw std::runtime_error(std::strerror(errno));
    return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}
#endif
}
