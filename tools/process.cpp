#include "process.h"

#include <algorithm>
#ifdef _WIN32
#include <cstdlib>
#include <filesystem>
#include <windows.h>

namespace irodori {
namespace {

namespace fs = std::filesystem;

fs::path executable(const std::string & program) {
    fs::path file(program);
    if (!file.has_extension()) file += L".exe";
    if (file.has_parent_path()) return file;
    const wchar_t * path = _wgetenv(L"PATH");
    if (!path) return {};
    // Do not search the working directory ahead of PATH as CreateProcess normally would.
    const std::wstring all(path);
    for (size_t at = 0; at < all.size();) {
        const size_t end = std::min(all.find(L';', at), all.size());
        auto dir = all.substr(at, end - at);
        at = end + 1;
        if (dir.size() >= 2 && dir.front() == L'"' && dir.back() == L'"') dir = dir.substr(1, dir.size() - 2);
        if (dir.empty()) continue;
        const auto candidate = fs::path(dir) / file;
        std::error_code error;
        if (fs::is_regular_file(candidate, error)) return candidate;
    }
    return {};
}

// The CRT treats backslashes literally except immediately before a quote.
std::wstring quote(const std::wstring & arg) {
    std::wstring result = L"\"";
    size_t slashes = 0;
    for (wchar_t c : arg) {
        if (c == L'\\') {
            ++slashes;
            continue;
        }
        result.append(c == L'"' ? 2 * slashes + 1 : slashes, L'\\');
        slashes = 0;
        result += c;
    }
    result.append(2 * slashes, L'\\');
    return result + L'"';
}

struct Handle {
    HANDLE value = nullptr;
    ~Handle() { close(); }
    void close() {
        if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value);
        value = nullptr;
    }
};

}  // namespace

bool on_path(const std::string & program) {
    return !executable(program).empty();
}

Finished run(const std::vector<std::string> & args, bool capture, bool quiet) {
    Finished f;
    if (args.empty()) return f;
    const auto program = executable(args.front());
    if (program.empty()) return f;
    std::wstring command = quote(program.native());
    for (size_t i = 1; i < args.size(); ++i) command += L" " + quote(fs::path(args[i]).native());

    SECURITY_ATTRIBUTES security{sizeof security, nullptr, TRUE};
    Handle null, error, reader, writer;
    null.value = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                             &security, OPEN_EXISTING, 0, nullptr);
    if (null.value == INVALID_HANDLE_VALUE) return f;
    if (capture && (!CreatePipe(&reader.value, &writer.value, &security, 0) ||
                    !SetHandleInformation(reader.value, HANDLE_FLAG_INHERIT, 0))) return f;
    STARTUPINFOEXW info{};
    info.StartupInfo.cb = sizeof info;
    info.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    info.StartupInfo.hStdInput = null.value;
    std::vector<HANDLE> inherit{null.value};
    if (capture) inherit.push_back(writer.value);
    if ((!quiet || !capture) && DuplicateHandle(GetCurrentProcess(), GetStdHandle(STD_ERROR_HANDLE), GetCurrentProcess(),
                                               &error.value, 0, TRUE, DUPLICATE_SAME_ACCESS)) inherit.push_back(error.value);
    const HANDLE diagnostic = error.value ? error.value : null.value;
    info.StartupInfo.hStdOutput = capture ? writer.value : diagnostic;
    info.StartupInfo.hStdError = quiet ? null.value : diagnostic;

    // Concurrent launches must not inherit one another's pipe writers, which would delay EOF.
    SIZE_T bytes = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
    std::vector<unsigned char> storage(bytes);
    info.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    if (!InitializeProcThreadAttributeList(info.lpAttributeList, 1, 0, &bytes)) return f;
    PROCESS_INFORMATION child{};
    const bool started = UpdateProcThreadAttribute(info.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                                   inherit.data(), inherit.size() * sizeof(HANDLE), nullptr, nullptr) &&
                         CreateProcessW(program.c_str(), command.data(), nullptr, nullptr, TRUE, EXTENDED_STARTUPINFO_PRESENT,
                                        nullptr, nullptr, &info.StartupInfo, &child);
    DeleteProcThreadAttributeList(info.lpAttributeList);
    if (!started) return f;
    CloseHandle(child.hThread);
    Handle process{child.hProcess};
    writer.close();
    if (capture) {
        char buffer[4096];
        DWORD n;
        while (ReadFile(reader.value, buffer, sizeof buffer, &n, nullptr) && n) f.out.append(buffer, n);
        reader.close();
    }
    DWORD status;
    if (WaitForSingleObject(process.value, INFINITE) == WAIT_OBJECT_0 && GetExitCodeProcess(process.value, &status)) f.code = (int) status;
    return f;
}

}  // namespace irodori
#else
#include <cerrno>
#include <cstdlib>
#include <fcntl.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

extern char ** environ;

namespace irodori {

Finished run(const std::vector<std::string> & args, bool capture, bool quiet) {
    Finished f;
    int pipe_fds[2] = {-1, -1};
    if (capture && pipe(pipe_fds) != 0) return f;
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_addopen(&actions, 0, "/dev/null", O_RDONLY, 0);
    if (capture) {
        posix_spawn_file_actions_adddup2(&actions, pipe_fds[1], 1);
        posix_spawn_file_actions_addclose(&actions, pipe_fds[0]);
        posix_spawn_file_actions_addclose(&actions, pipe_fds[1]);
    } else {
        posix_spawn_file_actions_adddup2(&actions, 2, 1);
    }
    if (quiet) posix_spawn_file_actions_addopen(&actions, 2, "/dev/null", O_WRONLY, 0);
    std::vector<char *> argv;
    for (const std::string & a : args) argv.push_back(const_cast<char *>(a.c_str()));
    argv.push_back(nullptr);
    pid_t pid = 0;
    const int spawned = posix_spawnp(&pid, argv[0], &actions, nullptr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&actions);
    if (capture) close(pipe_fds[1]);
    if (spawned != 0) {
        if (capture) close(pipe_fds[0]);
        return f;
    }
    if (capture) {
        char buffer[4096];
        for (ssize_t n; (n = read(pipe_fds[0], buffer, sizeof buffer)) != 0;) {
            if (n < 0 && errno == EINTR) continue;
            if (n < 0) break;
            f.out.append(buffer, (size_t) n);
        }
        close(pipe_fds[0]);
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    f.code = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
    return f;
}

bool on_path(const std::string & program) {
    const char * path = std::getenv("PATH");
    if (!path) return false;
    const std::string all = path;
    for (size_t at = 0; at <= all.size();) {
        const size_t end = std::min(all.find(':', at), all.size());
        const std::string candidate = (end > at ? all.substr(at, end - at) : std::string(".")) + "/" + program;
        if (access(candidate.c_str(), X_OK) == 0) return true;
        at = end + 1;
    }
    return false;
}

}  // namespace irodori
#endif
