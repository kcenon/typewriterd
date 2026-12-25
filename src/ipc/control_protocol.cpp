#include "typewriter/ipc/control_protocol.hpp"

#include <atomic>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <thread>
#include <unistd.h>

namespace typewriter::ipc {
namespace {

constexpr size_t kMaxMessageBytes = 16384;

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

JsonValue make_error(const std::string& msg) {
    JsonValue::Object obj;
    obj.emplace("ok", false);
    obj.emplace("error", msg);
    return JsonValue(std::move(obj));
}

}  // namespace

std::filesystem::path default_socket_path() {
    const char* home = std::getenv("HOME");
    const std::filesystem::path base =
        (home && *home) ? std::filesystem::path(home) : std::filesystem::temp_directory_path();
    return base / "Library" / "Application Support" / "typewriterd" / "run" / "control.sock";
}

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

    const std::string path_str = socket_path.string();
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
    const std::string path_str = socket_path.string();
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

}  // namespace typewriter::ipc
