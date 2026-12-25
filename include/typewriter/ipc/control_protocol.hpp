#pragma once

#include "typewriter/core/json.hpp"

#include <filesystem>
#include <functional>
#include <memory>
#include <string>

namespace typewriter::ipc {

[[nodiscard]] std::filesystem::path default_socket_path();

class ControlServer {
public:
    using HandlerFn = std::function<JsonValue(const JsonValue& request)>;

    ControlServer();
    ~ControlServer();

    ControlServer(const ControlServer&) = delete;
    ControlServer& operator=(const ControlServer&) = delete;

    [[nodiscard]] bool start(const std::filesystem::path& socket_path,
                             HandlerFn handler,
                             std::string& err);
    void stop();

    [[nodiscard]] bool is_running() const noexcept;
    [[nodiscard]] const std::filesystem::path& socket_path() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

class ControlClient {
public:
    [[nodiscard]] static bool send_request(const std::filesystem::path& socket_path,
                                           const JsonValue& request,
                                           JsonValue& response,
                                           std::string& err);
};

}  // namespace typewriter::ipc
