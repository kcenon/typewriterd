#include "typewriter/ipc/control_protocol.hpp"

#include "typewriter/core/path_utils.hpp"

#include <atomic>
#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <iomanip>
#include <sstream>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <aclapi.h>
#include <sddl.h>
#include <shlobj.h>
#else
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>
#endif

namespace typewriter::ipc {
namespace {

constexpr size_t kMaxMessageBytes = 16384;

JsonValue make_error(const std::string& msg) {
    JsonValue::Object obj;
    obj.emplace("ok", false);
    obj.emplace("error", msg);
    return JsonValue(std::move(obj));
}

#ifdef _WIN32

uint64_t fnv1a_64(std::string_view text) noexcept {
    uint64_t h = 14695981039346656037ULL;
    for (unsigned char c : text) {
        h ^= static_cast<uint64_t>(c);
        h *= 1099511628211ULL;
    }
    return h;
}

std::wstring utf8_to_wide(std::string_view s) {
    if (s.empty()) {
        return {};
    }
    const int needed = MultiByteToWideChar(
        CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (needed <= 0) {
        return {};
    }
    std::wstring out(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), needed);
    return out;
}

std::wstring pipe_name_for_path(const std::filesystem::path& socket_path) {
    const std::string raw = path_to_utf8(socket_path);
    if (raw.starts_with("\\\\.\\pipe\\") || raw.starts_with("//./pipe/")) {
        std::string fixed = raw;
        for (char& c : fixed) {
            if (c == '/') c = '\\';
        }
        return utf8_to_wide(fixed);
    }

    std::error_code ec;
    std::filesystem::path norm = std::filesystem::weakly_canonical(socket_path, ec);
    if (ec || norm.empty()) {
        norm = socket_path.lexically_normal();
    }
    std::string key = path_to_utf8(norm);
    for (char& c : key) {
        if (c == '/') {
            c = '\\';
        } else {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
    }
    std::ostringstream ss;
    ss << "\\\\.\\pipe\\typewriterd_" << std::hex << std::setfill('0') << std::setw(16)
       << fnv1a_64(key);
    return utf8_to_wide(ss.str());
}

struct OwnerSecurityAttr {
    SECURITY_ATTRIBUTES sa{};
    SECURITY_DESCRIPTOR sd{};
    PACL dacl = nullptr;
    bool valid = false;

    OwnerSecurityAttr() {
        HANDLE token = nullptr;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
            return;
        }
        DWORD needed = 0;
        GetTokenInformation(token, TokenUser, nullptr, 0, &needed);
        if (needed == 0) {
            CloseHandle(token);
            return;
        }
        std::vector<uint8_t> buf(needed);
        if (!GetTokenInformation(token, TokenUser, buf.data(), needed, &needed)) {
            CloseHandle(token);
            return;
        }
        CloseHandle(token);

        auto* token_user = reinterpret_cast<TOKEN_USER*>(buf.data());
        EXPLICIT_ACCESSW ea{};
        ea.grfAccessPermissions = GENERIC_ALL;
        ea.grfAccessMode = SET_ACCESS;
        ea.grfInheritance = NO_INHERITANCE;
        ea.Trustee.TrusteeForm = TRUSTEE_IS_SID;
        ea.Trustee.TrusteeType = TRUSTEE_IS_USER;
        ea.Trustee.ptstrName = reinterpret_cast<LPWSTR>(token_user->User.Sid);

        if (SetEntriesInAclW(1, &ea, nullptr, &dacl) != ERROR_SUCCESS || !dacl) {
            return;
        }
        if (!InitializeSecurityDescriptor(&sd, SECURITY_DESCRIPTOR_REVISION) ||
            !SetSecurityDescriptorDacl(&sd, TRUE, dacl, FALSE)) {
            LocalFree(dacl);
            dacl = nullptr;
            return;
        }
        sa.nLength = sizeof(SECURITY_ATTRIBUTES);
        sa.lpSecurityDescriptor = &sd;
        sa.bInheritHandle = FALSE;
        valid = true;
    }

    ~OwnerSecurityAttr() {
        if (dacl) {
            LocalFree(dacl);
            dacl = nullptr;
        }
    }

    SECURITY_ATTRIBUTES* ptr() noexcept { return valid ? &sa : nullptr; }
};

bool overlapped_write_all(HANDLE pipe,
                          const char* data,
                          size_t len,
                          HANDLE io_event,
                          DWORD timeout_ms) noexcept {
    size_t sent = 0;
    while (sent < len) {
        ResetEvent(io_event);
        OVERLAPPED ov{};
        ov.hEvent = io_event;
        DWORD written = 0;
        const DWORD chunk = static_cast<DWORD>(len - sent);
        BOOL ok = WriteFile(pipe, data + sent, chunk, &written, &ov);
        if (!ok) {
            const DWORD gle = GetLastError();
            if (gle != ERROR_IO_PENDING) {
                return false;
            }
            const DWORD w = WaitForSingleObject(io_event, timeout_ms);
            if (w != WAIT_OBJECT_0) {
                CancelIoEx(pipe, &ov);
                return false;
            }
            if (!GetOverlappedResult(pipe, &ov, &written, FALSE)) {
                return false;
            }
        }
        if (written == 0) {
            return false;
        }
        sent += static_cast<size_t>(written);
    }
    return true;
}

bool overlapped_read_line(HANDLE pipe,
                          std::string& out,
                          HANDLE io_event,
                          DWORD timeout_ms) noexcept {
    out.clear();
    char ch = '\0';
    while (out.size() < kMaxMessageBytes) {
        ResetEvent(io_event);
        OVERLAPPED ov{};
        ov.hEvent = io_event;
        DWORD nread = 0;
        BOOL ok = ReadFile(pipe, &ch, 1, &nread, &ov);
        if (!ok) {
            const DWORD gle = GetLastError();
            if (gle == ERROR_BROKEN_PIPE || gle == ERROR_PIPE_NOT_CONNECTED) {
                return !out.empty();
            }
            if (gle != ERROR_IO_PENDING) {
                return false;
            }
            const DWORD w = WaitForSingleObject(io_event, timeout_ms);
            if (w != WAIT_OBJECT_0) {
                CancelIoEx(pipe, &ov);
                return false;
            }
            if (!GetOverlappedResult(pipe, &ov, &nread, FALSE)) {
                const DWORD res_err = GetLastError();
                if (res_err == ERROR_BROKEN_PIPE) {
                    return !out.empty();
                }
                return false;
            }
        }
        if (nread == 0) {
            return !out.empty();
        }
        if (ch == '\n') {
            return true;
        }
        if (ch != '\r') {
            out.push_back(ch);
        }
    }
    return false;
}

#else

void set_socket_timeouts(int fd, int timeout_ms) noexcept {
    struct timeval tv{};
    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;
    (void)::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    (void)::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

bool write_all(int fd, const char* data, size_t len) noexcept {
    size_t sent = 0;
    while (sent < len) {
        const ssize_t n = ::write(fd, data + sent, len - sent);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        sent += static_cast<size_t>(n);
    }
    return true;
}

bool read_line(int fd, std::string& out) noexcept {
    out.clear();
    char ch = '\0';
    while (out.size() < kMaxMessageBytes) {
        const ssize_t n = ::read(fd, &ch, 1);
        if (n == 0) {
            return !out.empty();
        }
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (ch == '\n') {
            return true;
        }
        out.push_back(ch);
    }
    return false;
}

#endif

}  // namespace

std::filesystem::path default_socket_path() {
#ifdef _WIN32
    wchar_t* local_env = nullptr;
    size_t len = 0;
    if (_wdupenv_s(&local_env, &len, L"LOCALAPPDATA") == 0 && local_env != nullptr) {
        std::filesystem::path p(local_env);
        std::free(local_env);
        if (!p.empty()) {
            return p / "typewriterd" / "run" / "control.sock";
        }
    }
    PWSTR known = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &known)) && known) {
        std::filesystem::path p(known);
        CoTaskMemFree(known);
        if (!p.empty()) {
            return p / "typewriterd" / "run" / "control.sock";
        }
    }
    return std::filesystem::temp_directory_path() / "typewriterd" / "run" / "control.sock";
#else
    const char* home = std::getenv("HOME");
    const std::filesystem::path base =
        (home && *home) ? path_from_utf8(home) : std::filesystem::temp_directory_path();
    return base / "Library" / "Application Support" / "typewriterd" / "run" / "control.sock";
#endif
}

#ifdef _WIN32

struct ControlServer::Impl {
    std::filesystem::path socket_path;
    std::wstring pipe_name;
    HandlerFn handler;
    OwnerSecurityAttr security;
    HANDLE first_pipe = INVALID_HANDLE_VALUE;
    HANDLE stop_event = nullptr;
    HANDLE io_event = nullptr;
    std::atomic<bool> stop_flag{false};
    std::atomic<bool> running{false};
    std::thread server_thread;

    HANDLE create_pipe_instance() {
        return CreateNamedPipeW(
            pipe_name.c_str(),
            PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED,
            PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
            PIPE_UNLIMITED_INSTANCES,
            static_cast<DWORD>(kMaxMessageBytes),
            static_cast<DWORD>(kMaxMessageBytes),
            1500,
            security.ptr());
    }

    void handle_client(HANDLE pipe) {
        std::string line;
        JsonValue resp;
        if (!overlapped_read_line(pipe, line, io_event, 1500)) {
            resp = make_error("failed to read request");
        } else {
            JsonValue req;
            std::string parse_err;
            if (!JsonValue::parse(line, req, parse_err) || !req.is_object()) {
                resp = make_error(parse_err.empty() ? "request must be JSON object" : parse_err);
            } else if (handler) {
                resp = handler(req);
            } else {
                resp = make_error("no command handler configured");
            }
        }
        std::string out = resp.dump(false);
        out.push_back('\n');
        (void)overlapped_write_all(pipe, out.data(), out.size(), io_event, 1500);
        FlushFileBuffers(pipe);
        DisconnectNamedPipe(pipe);
    }

    void loop() {
        HANDLE pipe = first_pipe;
        first_pipe = INVALID_HANDLE_VALUE;

        while (!stop_flag.load(std::memory_order_acquire)) {
            if (pipe == INVALID_HANDLE_VALUE) {
                pipe = create_pipe_instance();
                if (pipe == INVALID_HANDLE_VALUE) {
                    if (WaitForSingleObject(stop_event, 50) == WAIT_OBJECT_0) {
                        break;
                    }
                    continue;
                }
            }

            ResetEvent(io_event);
            OVERLAPPED ov{};
            ov.hEvent = io_event;
            BOOL connected = ConnectNamedPipe(pipe, &ov);
            if (!connected) {
                const DWORD gle = GetLastError();
                if (gle == ERROR_PIPE_CONNECTED) {
                    connected = TRUE;
                } else if (gle == ERROR_IO_PENDING) {
                    HANDLE waits[2] = {stop_event, io_event};
                    const DWORD w = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
                    if (w == WAIT_OBJECT_0) {
                        CancelIoEx(pipe, &ov);
                        break;
                    }
                    if (w == WAIT_OBJECT_0 + 1) {
                        DWORD dummy = 0;
                        connected = GetOverlappedResult(pipe, &ov, &dummy, FALSE);
                    }
                }
            }

            if (connected && !stop_flag.load(std::memory_order_acquire)) {
                handle_client(pipe);
            }
            CloseHandle(pipe);
            pipe = INVALID_HANDLE_VALUE;
        }

        if (pipe != INVALID_HANDLE_VALUE) {
            CloseHandle(pipe);
        }
        running.store(false, std::memory_order_release);
    }
};

ControlServer::ControlServer() : impl_(std::make_unique<Impl>()) {}

ControlServer::~ControlServer() {
    stop();
}

bool ControlServer::start(const std::filesystem::path& socket_path,
                          HandlerFn handler,
                          std::string& err) {
    stop();
    if (socket_path.empty()) {
        err = "socket path is empty";
        return false;
    }

    impl_->pipe_name = pipe_name_for_path(socket_path);
    impl_->stop_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    impl_->io_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!impl_->stop_event || !impl_->io_event) {
        err = "CreateEventW failed";
        stop();
        return false;
    }

    impl_->first_pipe = impl_->create_pipe_instance();
    if (impl_->first_pipe == INVALID_HANDLE_VALUE) {
        err = "CreateNamedPipeW failed (" + std::to_string(GetLastError()) + ")";
        stop();
        return false;
    }

    impl_->socket_path = socket_path;
    impl_->handler = std::move(handler);
    impl_->stop_flag.store(false, std::memory_order_release);
    impl_->running.store(true, std::memory_order_release);
    Impl* raw = impl_.get();
    impl_->server_thread = std::thread([raw]() { raw->loop(); });
    return true;
}

void ControlServer::stop() {
    if (!impl_) {
        return;
    }
    impl_->stop_flag.store(true, std::memory_order_release);
    if (impl_->stop_event) {
        SetEvent(impl_->stop_event);
    }
    if (impl_->server_thread.joinable()) {
        impl_->server_thread.join();
    }
    if (impl_->first_pipe != INVALID_HANDLE_VALUE) {
        CloseHandle(impl_->first_pipe);
        impl_->first_pipe = INVALID_HANDLE_VALUE;
    }
    if (impl_->stop_event) {
        CloseHandle(impl_->stop_event);
        impl_->stop_event = nullptr;
    }
    if (impl_->io_event) {
        CloseHandle(impl_->io_event);
        impl_->io_event = nullptr;
    }
    impl_->socket_path.clear();
    impl_->pipe_name.clear();
    impl_->running.store(false, std::memory_order_release);
}

bool ControlServer::is_running() const noexcept {
    return impl_ && impl_->running.load(std::memory_order_acquire);
}

const std::filesystem::path& ControlServer::socket_path() const noexcept {
    return impl_->socket_path;
}

bool ControlClient::send_request(const std::filesystem::path& socket_path,
                                 const JsonValue& request,
                                 JsonValue& response,
                                 std::string& err) {
    if (socket_path.empty()) {
        err = "invalid socket path";
        return false;
    }
    const std::wstring pipe_name = pipe_name_for_path(socket_path);

    HANDLE pipe = INVALID_HANDLE_VALUE;
    for (int attempt = 0; attempt < 10; ++attempt) {
        pipe = CreateFileW(
            pipe_name.c_str(),
            GENERIC_READ | GENERIC_WRITE,
            0,
            nullptr,
            OPEN_EXISTING,
            FILE_FLAG_OVERLAPPED,
            nullptr);
        if (pipe != INVALID_HANDLE_VALUE) {
            break;
        }
        const DWORD gle = GetLastError();
        if (gle == ERROR_PIPE_BUSY) {
            if (!WaitNamedPipeW(pipe_name.c_str(), 200)) {
                continue;
            }
        } else {
            err = "cannot connect to typewriterd at " + path_to_utf8(socket_path) +
                  " (Win32 error " + std::to_string(gle) + ")";
            return false;
        }
    }

    if (pipe == INVALID_HANDLE_VALUE) {
        err = "timed out connecting to typewriterd at " + path_to_utf8(socket_path);
        return false;
    }

    HANDLE io_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!io_event) {
        CloseHandle(pipe);
        err = "CreateEventW failed";
        return false;
    }

    std::string payload = request.dump(false);
    payload.push_back('\n');
    const bool wrote = overlapped_write_all(pipe, payload.data(), payload.size(), io_event, 2000);
    std::string line;
    const bool read_ok = wrote && overlapped_read_line(pipe, line, io_event, 2000);
    CloseHandle(io_event);
    CloseHandle(pipe);

    if (!wrote) {
        err = "failed writing IPC request";
        return false;
    }
    if (!read_ok) {
        err = "failed reading IPC response";
        return false;
    }
    return JsonValue::parse(line, response, err);
}

#else

struct ControlServer::Impl {
    std::filesystem::path socket_path;
    HandlerFn handler;
    int listen_fd = -1;
    std::atomic<bool> stop_flag{false};
    std::atomic<bool> running{false};
    std::thread server_thread;

    void handle_client(int client_fd) {
        set_socket_timeouts(client_fd, 1500);
        std::string line;
        JsonValue resp;
        if (!read_line(client_fd, line)) {
            resp = make_error("failed to read request");
        } else {
            JsonValue req;
            std::string parse_err;
            if (!JsonValue::parse(line, req, parse_err) || !req.is_object()) {
                resp = make_error(parse_err.empty() ? "request must be JSON object" : parse_err);
            } else if (handler) {
                resp = handler(req);
            } else {
                resp = make_error("no command handler configured");
            }
        }

        std::string out = resp.dump(false);
        out.push_back('\n');
        (void)write_all(client_fd, out.data(), out.size());
        ::close(client_fd);
    }

    void loop() {
        while (!stop_flag.load(std::memory_order_acquire)) {
            struct pollfd pfd{};
            pfd.fd = listen_fd;
            pfd.events = POLLIN;
            const int rc = ::poll(&pfd, 1, 100);
            if (rc < 0) {
                if (errno == EINTR) continue;
                break;
            }
            if (rc == 0) {
                continue;
            }
            if (pfd.revents & POLLIN) {
                const int client_fd = ::accept(listen_fd, nullptr, nullptr);
                if (client_fd >= 0) {
                    handle_client(client_fd);
                }
            }
        }
        running.store(false, std::memory_order_release);
    }
};

ControlServer::ControlServer() : impl_(std::make_unique<Impl>()) {}

ControlServer::~ControlServer() {
    stop();
}

bool ControlServer::start(const std::filesystem::path& socket_path,
                          HandlerFn handler,
                          std::string& err) {
    stop();

    const std::string path_str = path_to_utf8(socket_path);
    struct sockaddr_un addr{};
    if (path_str.empty() || path_str.size() >= sizeof(addr.sun_path)) {
        err = "socket path too long or empty: " + path_str;
        return false;
    }

    std::error_code ec;
    if (!socket_path.parent_path().empty()) {
        const bool created = std::filesystem::create_directories(socket_path.parent_path(), ec);
        if (ec) {
            err = "failed creating socket directory: " + ec.message();
            return false;
        }
        if (created) {
            ::chmod(socket_path.parent_path().c_str(), 0700);
        }
    }

    const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) {
        err = std::string("socket() failed: ") + std::strerror(errno);
        return false;
    }

    (void)::unlink(path_str.c_str());
    addr.sun_family = AF_UNIX;
    std::strncpy(addr.sun_path, path_str.c_str(), sizeof(addr.sun_path) - 1);

    if (::bind(fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) != 0) {
        err = std::string("bind() failed: ") + std::strerror(errno);
        ::close(fd);
        return false;
    }
    ::chmod(path_str.c_str(), 0600);

    if (::listen(fd, 8) != 0) {
        err = std::string("listen() failed: ") + std::strerror(errno);
        ::close(fd);
        (void)::unlink(path_str.c_str());
        return false;
    }

    impl_->socket_path = socket_path;
    impl_->handler = std::move(handler);
    impl_->listen_fd = fd;
    impl_->stop_flag.store(false, std::memory_order_release);
    impl_->running.store(true, std::memory_order_release);
    Impl* raw = impl_.get();
    impl_->server_thread = std::thread([raw]() { raw->loop(); });
    return true;
}

void ControlServer::stop() {
    if (!impl_) {
        return;
    }
    impl_->stop_flag.store(true, std::memory_order_release);
    if (impl_->server_thread.joinable()) {
        impl_->server_thread.join();
    }
    if (impl_->listen_fd >= 0) {
        ::close(impl_->listen_fd);
        impl_->listen_fd = -1;
    }
    if (!impl_->socket_path.empty()) {
        (void)::unlink(impl_->socket_path.c_str());
        impl_->socket_path.clear();
    }
    impl_->running.store(false, std::memory_order_release);
}

bool ControlServer::is_running() const noexcept {
    return impl_ && impl_->running.load(std::memory_order_acquire);
}

const std::filesystem::path& ControlServer::socket_path() const noexcept {
    return impl_->socket_path;
}

bool ControlClient::send_request(const std::filesystem::path& socket_path,
                                 const JsonValue& request,
                                 JsonValue& response,
                                 std::string& err) {
    const std::string path_str = path_to_utf8(socket_path);
    struct sockaddr_un addr{};
    if (path_str.empty() || path_str.size() >= sizeof(addr.sun_path)) {
        err = "invalid socket path: " + path_str;
        return false;
    }

    const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) {
        err = std::string("socket() failed: ") + std::strerror(errno);
        return false;
    }
    set_socket_timeouts(fd, 2000);

    addr.sun_family = AF_UNIX;
    std::strncpy(addr.sun_path, path_str.c_str(), sizeof(addr.sun_path) - 1);

    if (::connect(fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) != 0) {
        err = std::string("cannot connect to typewriterd at ") + path_str +
              " (" + std::strerror(errno) + ")";
        ::close(fd);
        return false;
    }

    std::string payload = request.dump(false);
    payload.push_back('\n');
    if (!write_all(fd, payload.data(), payload.size())) {
        err = "failed writing IPC request";
        ::close(fd);
        return false;
    }

    std::string line;
    if (!read_line(fd, line)) {
        err = "failed reading IPC response";
        ::close(fd);
        return false;
    }
    ::close(fd);

    if (!JsonValue::parse(line, response, err)) {
        return false;
    }
    return true;
}

#endif

}  // namespace typewriter::ipc
