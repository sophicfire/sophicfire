// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Windows port (docs/commands/release.md, "Windows"): the few POSIX calls the child processes use (Python scripts and
// plugins, OCCT's edge worker), with the same names and meanings, over Windows' processes and pipes. Elsewhere this
// header only includes the system's own. What differs:
//   - a pipe's reading end never waits: read() gives -1 with errno EAGAIN when nothing is there, 0 at its end (as our
//     ends are set on POSIX, O_NONBLOCK); a write waits while the pipe is full;
//   - a child is started by spawnProcess (below), in a job of its own: it and what it started end with it, and with us;
//   - kill() knows SIGKILL (end it, or with -pid its whole job) and 0 (is it there).
#ifndef _WIN32
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#else
#include <cerrno>
#include <csignal>
#include <io.h>
#include <process.h>
#include <string>
#include <vector>

using ssize_t = long long;
using pid_t = int;
using nfds_t = unsigned;

#define WNOHANG 1
#ifndef SIGKILL
#define SIGKILL 9
#define SIGBUS 10
#define SIGALRM 14
#endif
// A status as waitpid gives it: the signal in the low 7 bits (a crash: Windows' exception code turned into the signal
// it stands for), else the exit code in the next 8.
#define WIFSIGNALED(s) (((s) & 0x7f) != 0)
#define WTERMSIG(s) ((s) & 0x7f)
#define WIFEXITED(s) (((s) & 0x7f) == 0)
#define WEXITSTATUS(s) (((s) >> 8) & 0xff)

// Winsock has names like these for its sockets, with other values; ours are for file numbers, and the program has no
// other use of them.
#undef POLLIN
#undef POLLOUT
#undef POLLERR
#undef POLLHUP
#define POLLIN 0x001
#define POLLOUT 0x004
#define POLLERR 0x008
#define POLLHUP 0x010

namespace dn::winposix {
struct pollfd {
    int fd;
    short events;
    short revents;
};
int pipe(int fds[2]);
ssize_t read(int fd, void* buf, size_t n);
ssize_t write(int fd, const void* buf, size_t n);
int close(int fd);
int poll(pollfd* fds, nfds_t n, int timeoutMs);
int kill(pid_t pid, int sig);
pid_t waitpid(pid_t pid, int* status, int flags);
int usleep(unsigned us);
// Starts `args` (args[0] the program, UTF-8) with fds[0..4] as its files 0 to 4 (-1: the null device for 0 to 2, not
// there above), `env` its whole environment ("NAME=value"; empty: ours). 0, or an errno value with `why` in words.
int spawnProcess(pid_t* pid, const std::vector<std::string>& args, const int fds[5], const std::vector<std::string>& env, std::string& why);
double cpuSeconds(pid_t pid);       // the processor time it has used; negative when it cannot be read
double residentBytes();             // this process's memory in use (its working set), 0 when it cannot be read
double privateBytes();              // what it holds of its own
double physicalBytes();             // the machine's memory, 0 when it cannot be read
double processAgeMs();              // since it was started; negative when it cannot be read
std::string selfFolder();           // the folder this program is in, UTF-8, without a slash at the end
}  // namespace dn::winposix

#ifdef DN_WINPOSIX_NAMES  // the files that work child processes: seen first by the code in dn and its inner namespaces
namespace dn {
using winposix::close;
using winposix::kill;
using winposix::pipe;
using winposix::poll;
using winposix::pollfd;
using winposix::read;
using winposix::usleep;
using winposix::waitpid;
using winposix::write;
}  // namespace dn
#endif
#endif
