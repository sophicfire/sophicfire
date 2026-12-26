// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// See WinPosix.h. Nothing here elsewhere than on Windows.
#include "core/WinPosix.h"

#ifdef _WIN32
#include <windows.h>
// after windows.h
#include <fcntl.h>
#include <psapi.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <map>
#include <mutex>

namespace dn::winposix {

namespace {

std::wstring wide(const std::string& s)
{
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
    return w;
}

std::string utf8(const wchar_t* w, int len = -1)
{
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, len, nullptr, 0, nullptr, nullptr);
    std::string s(size_t(std::max(n, 0)), '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w, len, s.data(), n, nullptr, nullptr);
    if (len < 0 && !s.empty()) s.pop_back();  // the closing zero
    return s;
}

HANDLE handleOf(int fd) { return fd < 0 ? INVALID_HANDLE_VALUE : reinterpret_cast<HANDLE>(_get_osfhandle(fd)); }

struct Child {
    HANDLE process = nullptr, job = nullptr;
};
std::mutex& childrenMutex()
{
    static std::mutex m;
    return m;
}
std::map<pid_t, Child>& children()
{
    static std::map<pid_t, Child> c;
    return c;
}
bool childOf(pid_t pid, Child& c)
{
    std::lock_guard<std::mutex> l(childrenMutex());
    const auto it = children().find(pid);
    if (it == children().end()) return false;
    c = it->second;
    return true;
}

constexpr DWORD kKilled = 0xE0534B4C;  // the exit code kill() ends a process with

int statusOf(DWORD code)
{
    switch (code) {
    case kKilled: return SIGKILL;
    case EXCEPTION_ACCESS_VIOLATION:
    case EXCEPTION_STACK_OVERFLOW:
    case EXCEPTION_ARRAY_BOUNDS_EXCEEDED: return SIGSEGV;
    case EXCEPTION_ILLEGAL_INSTRUCTION: return SIGILL;
    case EXCEPTION_INT_DIVIDE_BY_ZERO:
    case EXCEPTION_FLT_DIVIDE_BY_ZERO: return SIGFPE;
    case 0xC0000409: return 6;    // abort() and the library's own checks (SIGABRT as POSIX numbers it)
    case 0xC0000374: return 6;    // a broken heap
    default: break;
    }
    if (code >= 0xC0000000) return SIGSEGV;
    return int(code & 0xff) << 8;
}

// One argument the way the C library reads a command line back.
void quote(std::wstring& line, const std::wstring& a)
{
    if (!line.empty()) line += L' ';
    if (!a.empty() && a.find_first_of(L" \t\n\v\"") == std::wstring::npos) {
        line += a;
        return;
    }
    line += L'"';
    size_t slashes = 0;
    for (wchar_t c : a) {
        if (c == L'\\') {
            ++slashes;
            continue;
        }
        line.append(c == L'"' ? slashes * 2 + 1 : slashes, L'\\');
        slashes = 0;
        line += c;
    }
    line.append(slashes * 2, L'\\');
    line += L'"';
}

// A short wait: Sleep(1) is up to 15 ms, too long for a script's many small calls.
void shortWait()
{
    thread_local HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, 0x00000002 /* high resolution */, TIMER_ALL_ACCESS);
    LARGE_INTEGER due;
    due.QuadPart = -5000;  // 0.5 ms
    if (timer && SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE)) WaitForSingleObject(timer, 20);
    else Sleep(1);
}

}  // namespace

int pipe(int fds[2]) { return _pipe(fds, 1 << 20, _O_BINARY | _O_NOINHERIT); }

ssize_t read(int fd, void* buf, size_t n)
{
    const HANDLE h = handleOf(fd);
    DWORD there = 0;
    if (h == INVALID_HANDLE_VALUE) return errno = EBADF, -1;
    if (!PeekNamedPipe(h, nullptr, 0, nullptr, &there, nullptr)) {
        if (GetLastError() == ERROR_BROKEN_PIPE) return 0;
        return errno = EIO, -1;
    }
    if (!there) return errno = EAGAIN, -1;
    DWORD got = 0;
    if (!ReadFile(h, buf, DWORD(std::min<size_t>(n, there)), &got, nullptr)) {
        if (GetLastError() == ERROR_BROKEN_PIPE) return 0;
        return errno = EIO, -1;
    }
    return ssize_t(got);
}

ssize_t write(int fd, const void* buf, size_t n)
{
    const HANDLE h = handleOf(fd);
    DWORD put = 0;
    if (h == INVALID_HANDLE_VALUE) return errno = EBADF, -1;
    if (!WriteFile(h, buf, DWORD(std::min<size_t>(n, 1 << 16)), &put, nullptr)) return errno = EPIPE, -1;
    return ssize_t(put);
}

int close(int fd) { return _close(fd); }

int poll(pollfd* fds, nfds_t n, int timeoutMs)
{
    using Clock = std::chrono::steady_clock;
    const auto until = Clock::now() + std::chrono::milliseconds(std::max(timeoutMs, 0));
    for (int round = 0;; ++round) {
        int ready = 0;
        for (nfds_t i = 0; i < n; ++i) {
            fds[i].revents = 0;
            if (fds[i].events & POLLIN) {
                DWORD there = 0;
                if (!PeekNamedPipe(handleOf(fds[i].fd), nullptr, 0, nullptr, &there, nullptr)) fds[i].revents |= POLLHUP;
                else if (there) fds[i].revents |= POLLIN;
            }
            if (fds[i].events & POLLOUT) fds[i].revents |= POLLOUT;  // a write waits or fails by itself
            if (fds[i].revents) ++ready;
        }
        if (ready || (timeoutMs >= 0 && Clock::now() >= until)) return ready;
        if (round < 200) SwitchToThread();
        else shortWait();
    }
}

int kill(pid_t pid, int sig)
{
    Child c;
    const bool group = pid < 0;
    if (group) pid = -pid;
    if (sig == 0) {
        const HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, DWORD(pid));
        if (!h) return errno = GetLastError() == ERROR_ACCESS_DENIED ? EPERM : ESRCH, -1;
        const bool there = WaitForSingleObject(h, 0) == WAIT_TIMEOUT;
        CloseHandle(h);
        return there ? 0 : (errno = ESRCH, -1);
    }
    if (!childOf(pid, c)) return errno = ESRCH, -1;  // only our own children
    const BOOL ok = group && c.job ? TerminateJobObject(c.job, kKilled) : TerminateProcess(c.process, kKilled);
    return ok ? 0 : (errno = EPERM, -1);
}

pid_t waitpid(pid_t pid, int* status, int flags)
{
    Child c;
    if (!childOf(pid, c)) return errno = ECHILD, -1;
    if (WaitForSingleObject(c.process, flags & WNOHANG ? 0 : INFINITE) == WAIT_TIMEOUT) return 0;
    DWORD code = 0;
    GetExitCodeProcess(c.process, &code);
    if (status) *status = statusOf(code);
    {
        std::lock_guard<std::mutex> l(childrenMutex());
        children().erase(pid);
    }
    CloseHandle(c.process);
    if (c.job) CloseHandle(c.job);  // what it left running ends here
    return pid;
}

int usleep(unsigned us)
{
    if (us < 2000) shortWait();
    else Sleep(us / 1000);
    return 0;
}

int spawnProcess(pid_t* pid, const std::vector<std::string>& args, const int fds[5], const std::vector<std::string>& env, std::string& why)
{
    auto failed = [&](const char* what) {
        const DWORD e = GetLastError();
        wchar_t* text = nullptr;
        const DWORD n = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, e, 0,
                                       reinterpret_cast<wchar_t*>(&text), 0, nullptr);
        why = n ? utf8(text, int(n)) : std::string(what) + ", error " + std::to_string(e);
        if (text) LocalFree(text);
        while (!why.empty() && (why.back() == '\n' || why.back() == '\r' || why.back() == ' ')) why.pop_back();
        return e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND ? ENOENT : EACCES;
    };
    // The child's own copies of its files, ones it inherits; only these are handed over (the handle list below).
    HANDLE h[5];
    std::vector<HANDLE> pass;
    auto closePassed = [&] {
        for (HANDLE x : pass) CloseHandle(x);
    };
    for (int i = 0; i < 5; ++i) {
        h[i] = INVALID_HANDLE_VALUE;
        if (fds[i] >= 0) {
            if (!DuplicateHandle(GetCurrentProcess(), handleOf(fds[i]), GetCurrentProcess(), &h[i], 0, TRUE, DUPLICATE_SAME_ACCESS)) {
                const int rc = failed("a pipe could not be handed over");
                closePassed();
                return rc;
            }
        } else if (i < 3) {
            SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
            h[i] = CreateFileW(L"NUL", i ? GENERIC_WRITE : GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
        }
        if (h[i] != INVALID_HANDLE_VALUE) pass.push_back(h[i]);
    }
    // Files 3 and 4: the C library's own way of handing files to a child (a count, a flag byte each, the handles).
    std::vector<unsigned char> table(sizeof(int) + 5 + 5 * sizeof(HANDLE));
    const int count = 5;
    std::memcpy(table.data(), &count, sizeof count);
    for (int i = 0; i < 5; ++i) {
        const bool there = h[i] != INVALID_HANDLE_VALUE;
        table[sizeof(int) + size_t(i)] = !there ? 0 : fds[i] >= 0 ? 0x01 | 0x08 /* open, a pipe */ : 0x01 | 0x40 /* a device */;
        std::memcpy(table.data() + sizeof(int) + 5 + size_t(i) * sizeof(HANDLE), &h[i], sizeof(HANDLE));
    }
    SIZE_T listSize = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &listSize);
    std::vector<unsigned char> list(listSize);
    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof si;
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput = h[0];
    si.StartupInfo.hStdOutput = h[1];
    si.StartupInfo.hStdError = h[2];
    si.StartupInfo.cbReserved2 = WORD(table.size());
    si.StartupInfo.lpReserved2 = table.data();
    si.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(list.data());
    if (!InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &listSize) ||
        !UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, pass.data(), pass.size() * sizeof(HANDLE), nullptr, nullptr)) {
        const int rc = failed("the files could not be handed over");
        closePassed();
        return rc;
    }
    std::wstring line, block;
    for (const std::string& a : args) quote(line, wide(a));
    if (!env.empty()) {
        std::vector<std::wstring> sorted;
        for (const std::string& e : env) sorted.push_back(wide(e));
        std::sort(sorted.begin(), sorted.end(), [](const std::wstring& a, const std::wstring& b) { return _wcsicmp(a.c_str(), b.c_str()) < 0; });
        for (const std::wstring& e : sorted) block.append(e).push_back(L'\0');
        block.push_back(L'\0');
    }
    const std::wstring program = wide(args.empty() ? std::string() : args.front());
    PROCESS_INFORMATION pi{};
    const BOOL ok = CreateProcessW(program.c_str(), line.data(), nullptr, nullptr, TRUE,
                                   CREATE_NO_WINDOW | CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT | EXTENDED_STARTUPINFO_PRESENT,
                                   env.empty() ? nullptr : block.data(), nullptr, &si.StartupInfo, &pi);
    const int rc = ok ? 0 : failed("it could not be started");
    DeleteProcThreadAttributeList(si.lpAttributeList);
    closePassed();
    if (!ok) return rc;
    Child c;
    c.process = pi.hProcess;
    c.job = CreateJobObjectW(nullptr, nullptr);
    if (c.job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION lim{};
        lim.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION;
        SetInformationJobObject(c.job, JobObjectExtendedLimitInformation, &lim, sizeof lim);
        if (!AssignProcessToJobObject(c.job, pi.hProcess)) {
            CloseHandle(c.job);
            c.job = nullptr;
        }
    }
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    {
        std::lock_guard<std::mutex> l(childrenMutex());
        children()[pid_t(pi.dwProcessId)] = c;
    }
    *pid = pid_t(pi.dwProcessId);
    return 0;
}

double cpuSeconds(pid_t pid)
{
    Child c;
    FILETIME a, b, kernel, user;
    if (pid == pid_t(GetCurrentProcessId())) c.process = GetCurrentProcess();
    else if (!childOf(pid, c)) return -1;
    if (!GetProcessTimes(c.process, &a, &b, &kernel, &user)) return -1;
    auto s = [](const FILETIME& t) { return 1e-7 * double((ULONGLONG(t.dwHighDateTime) << 32) | t.dwLowDateTime); };
    return s(kernel) + s(user);
}

double residentBytes()
{
    PROCESS_MEMORY_COUNTERS m{};
    return K32GetProcessMemoryInfo(GetCurrentProcess(), &m, sizeof m) ? double(m.WorkingSetSize) : 0;
}

double physicalBytes()
{
    MEMORYSTATUSEX m;
    m.dwLength = sizeof m;
    return GlobalMemoryStatusEx(&m) ? double(m.ullTotalPhys) : 0;
}

double privateBytes()
{
    PROCESS_MEMORY_COUNTERS_EX m{};
    return K32GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&m), sizeof m) ? double(m.PrivateUsage) : 0;
}

double processAgeMs()
{
    FILETIME start, b, c, d, now;
    if (!GetProcessTimes(GetCurrentProcess(), &start, &b, &c, &d)) return -1;
    GetSystemTimePreciseAsFileTime(&now);
    auto ms = [](const FILETIME& t) { return 1e-4 * double((ULONGLONG(t.dwHighDateTime) << 32) | t.dwLowDateTime); };
    return ms(now) - ms(start);
}

std::string selfFolder()
{
    std::wstring w(32768, L'\0');
    w.resize(GetModuleFileNameW(nullptr, w.data(), DWORD(w.size())));
    const size_t slash = w.find_last_of(L"\\/");
    return slash == std::wstring::npos ? std::string() : utf8(w.c_str(), int(slash));
}

}  // namespace dn::winposix
#endif
