// Runs another program, without a shell: ffmpeg and curl
#include "common.h"

#ifdef _WIN32
#include <windows.h>

#include <condition_variable>

namespace {

struct Closed {
    HANDLE h = nullptr;
    ~Closed() { close(); }
    void close() {
        if (h) CloseHandle(h);
        h = nullptr;
    }
};

std::wstring wide(const std::string& s) {
    std::wstring w(size_t(MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0)), 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), int(w.size()));
    return w;
}

}  // namespace

Bytes run_program(const fs::path& program, const std::vector<std::string>& options, const Bytes& in, const std::function<void(const Bytes&)>& told, int limit) {
    const std::string name = program.filename().string();
    SECURITY_ATTRIBUTES pass = {sizeof pass, nullptr, TRUE};
    Closed theirs[3], ours[3];
    for (int i = 0; i < 3; ++i) {
        if (!CreatePipe(i ? &ours[i].h : &theirs[i].h, i ? &theirs[i].h : &ours[i].h, &pass, 1 << 16)) throw std::runtime_error("no pipe for " + name);
        SetHandleInformation(ours[i].h, HANDLE_FLAG_INHERIT, 0);
    }
    // Only these three: a handle that another program got by chance would keep a pipe open
    HANDLE list[3] = {theirs[0].h, theirs[1].h, theirs[2].h};
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    Bytes room(size);
    STARTUPINFOEXW start = {};
    start.StartupInfo.cb = sizeof start;
    start.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    start.StartupInfo.hStdInput = list[0], start.StartupInfo.hStdOutput = list[1], start.StartupInfo.hStdError = list[2];
    start.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(room.data());
    if (!InitializeProcThreadAttributeList(start.lpAttributeList, 1, 0, &size) ||
        !UpdateProcThreadAttribute(start.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, list, sizeof list, nullptr, nullptr))
        throw std::runtime_error(name + " cannot be started");
    std::wstring line = L"\"" + program.wstring() + L"\"";
    for (const std::string& o : options) line += L" \"" + wide(o) + L"\"";  // no option has quotation marks in it, or ends with a backslash
    PROCESS_INFORMATION made = {};
    const BOOL began = CreateProcessW(program.c_str(), line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT | BELOW_NORMAL_PRIORITY_CLASS, nullptr,
                                      nullptr, &start.StartupInfo, &made);
    DeleteProcThreadAttributeList(start.lpAttributeList);
    if (!began) throw std::runtime_error(name + " cannot be started (error " + std::to_string(GetLastError()) + ")");
    Closed process{made.hProcess}, thread{made.hThread};
    for (Closed& t : theirs) t.close();

    std::exception_ptr error;
    Bytes out;
    std::string complaint;
    {
        std::jthread watch([&](std::stop_token ended) {
            if (!limit) return;
            std::mutex m;
            std::condition_variable_any wait;
            std::unique_lock guard(m);
            wait.wait_for(guard, ended, std::chrono::seconds(limit), [] { return false; });
            if (!ended.stop_requested()) TerminateProcess(process.h, 1);
        });
        std::jthread feed([&] {
            for (size_t at = 0; at < in.size();) {
                DWORD done = 0;
                if (!WriteFile(ours[0].h, in.data() + at, DWORD(std::min<size_t>(in.size() - at, 1 << 16)), &done, nullptr)) break;  // it has ended: see its exit code
                at += done;
            }
            ours[0].close();
        });
        std::jthread listen([&] {
            char text[512];
            for (DWORD got; ReadFile(ours[2].h, text, sizeof text, &got, nullptr) && got;)
                if (complaint.size() < 2000) complaint.append(text, got);
        });
        Bytes piece(1 << 16);
        for (DWORD got; ReadFile(ours[1].h, piece.data(), DWORD(piece.size()), &got, nullptr) && got;) {
            out.insert(out.end(), piece.begin(), piece.begin() + got);
            if (!error) try {
                    told(out);
                } catch (...) {  // stopped
                    error = std::current_exception();
                    TerminateProcess(process.h, 1);
                }
        }
    }
    WaitForSingleObject(process.h, INFINITE);
    if (error) std::rethrow_exception(error);
    DWORD code = 1;
    GetExitCodeProcess(process.h, &code);
    if (code) throw std::runtime_error(name + " ended with an error: " + complaint);
    return out;
}
#else
#include <csignal>
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;

Bytes run_program(const fs::path& program, const std::vector<std::string>& options, const Bytes& in, const std::function<void(const Bytes&)>& told, int limit) {
    const std::string name = program.filename().string();
    struct Ends {
        int fd[6] = {-1, -1, -1, -1, -1, -1};  // input, output and complaints: where to read and where to write
        ~Ends() { for (int& f : fd) close(f); }
        static void close(int& f) {
            if (f >= 0) ::close(f);
            f = -1;
        }
    } ends;
    // Closed in every program that is started: one that another thread starts now would keep a pipe open
    for (int i = 0; i < 3; ++i)
        if (pipe2(ends.fd + 2 * i, O_CLOEXEC)) throw std::runtime_error("no pipe for " + name);
    int &feed = ends.fd[1], &output = ends.fd[2], &complaints = ends.fd[4];
    std::vector<std::string> words = {program.string()};
    words.insert(words.end(), options.begin(), options.end());
    std::vector<char*> line;
    for (std::string& w : words) line.push_back(w.data());
    line.push_back(nullptr);
    posix_spawn_file_actions_t places;
    posix_spawn_file_actions_init(&places);
    posix_spawn_file_actions_adddup2(&places, ends.fd[0], 0);
    posix_spawn_file_actions_adddup2(&places, ends.fd[3], 1);
    posix_spawn_file_actions_adddup2(&places, ends.fd[5], 2);
    // This program ignores SIGPIPE below, and would pass that on
    posix_spawnattr_t how;
    posix_spawnattr_init(&how);
    sigset_t usual;
    sigemptyset(&usual);
    sigaddset(&usual, SIGPIPE);
    posix_spawnattr_setsigdefault(&how, &usual);
    posix_spawnattr_setflags(&how, POSIX_SPAWN_SETSIGDEF);
    static const auto ignored = signal(SIGPIPE, SIG_IGN);  // writing to a program that has ended is an error like any other
    (void)ignored;
    pid_t id = 0;
    const int failed = posix_spawnp(&id, program.c_str(), &places, &how, line.data(), environ);
    posix_spawn_file_actions_destroy(&places);
    posix_spawnattr_destroy(&how);
    if (failed) throw std::runtime_error(name + " cannot be started: " + std::strerror(failed));
    for (const int i : {0, 3, 5}) Ends::close(ends.fd[i]);
    fcntl(feed, F_SETFL, O_NONBLOCK);

    std::exception_ptr error;
    Bytes out, piece(1 << 16);
    std::string complaint;
    size_t sent = 0;
    bool late = false;
    const auto began = std::chrono::steady_clock::now();
    if (in.empty()) Ends::close(feed);
    while (output >= 0 || complaints >= 0) {
        pollfd wait[3] = {{output, POLLIN, 0}, {complaints, POLLIN, 0}, {feed, POLLOUT, 0}};  // those closed are -1, which poll leaves out
        poll(wait, 3, 200);
        if (limit && !late && std::chrono::steady_clock::now() - began > std::chrono::seconds(limit)) late = true, kill(id, SIGKILL);
        if (wait[0].revents) {
            const ssize_t got = ::read(output, piece.data(), piece.size());
            if (got <= 0) Ends::close(output);
            else out.insert(out.end(), piece.begin(), piece.begin() + got);
        }
        if (wait[1].revents) {
            const ssize_t got = ::read(complaints, piece.data(), piece.size());
            if (got <= 0) Ends::close(complaints);
            else if (complaint.size() < 2000) complaint.append(piece.begin(), piece.begin() + std::min<ssize_t>(got, 2000));
        }
        if (wait[2].revents) {
            const ssize_t done = ::write(feed, in.data() + sent, std::min<size_t>(in.size() - sent, 1 << 16));
            if (done > 0) sent += size_t(done);
            if (sent == in.size() || (done < 0 && errno != EAGAIN && errno != EINTR)) Ends::close(feed);  // it has ended: see its exit code
        }
        if (!error) try {
                told(out);
            } catch (...) {  // stopped
                error = std::current_exception();
                kill(id, SIGKILL);
            }
    }
    int status = 0;
    while (waitpid(id, &status, 0) < 0 && errno == EINTR) {}
    if (error) std::rethrow_exception(error);
    if (!WIFEXITED(status) || WEXITSTATUS(status)) throw std::runtime_error(name + " ended with an error: " + complaint);
    return out;
}
#endif
