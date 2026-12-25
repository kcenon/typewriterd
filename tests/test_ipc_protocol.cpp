#include "test_framework.hpp"
#include "typewriter/ipc/control_protocol.hpp"

#include <filesystem>

TEST_CASE("IPC ControlServer and ControlClient round-trip") {
    const std::filesystem::path sock_path =
        std::filesystem::path(TYPEWRITERD_TEST_BUILD_DIR) / "test_control.sock";
    std::error_code ec;
    std::filesystem::remove(sock_path, ec);

    typewriter::ipc::ControlServer server;
    std::string err;
    const bool started = server.start(
        sock_path,
        [](const typewriter::JsonValue& req) -> typewriter::JsonValue {
            const auto* cmd = req.find("cmd");
            typewriter::JsonValue::Object obj;
            if (cmd && cmd->as_string() && *cmd->as_string() == "ping") {
                obj.emplace("ok", true);
                obj.emplace("pong", 42);
            } else {
                obj.emplace("ok", false);
                obj.emplace("error", "unknown command");
            }
            return typewriter::JsonValue(std::move(obj));
        },
        err);
    REQUIRE(started);
    REQUIRE(server.is_running());

    typewriter::JsonValue::Object req_obj;
    req_obj.emplace("cmd", "ping");
    typewriter::JsonValue resp;
    REQUIRE(typewriter::ipc::ControlClient::send_request(
        sock_path, typewriter::JsonValue(std::move(req_obj)), resp, err));
    REQUIRE(resp.find("ok") != nullptr);
    REQUIRE(*resp.find("ok")->as_bool() == true);
    REQUIRE(*resp.find("pong")->as_number() == 42.0);

    typewriter::JsonValue::Object bad_obj;
    bad_obj.emplace("cmd", "bogus");
    typewriter::JsonValue bad_resp;
    REQUIRE(typewriter::ipc::ControlClient::send_request(
        sock_path, typewriter::JsonValue(std::move(bad_obj)), bad_resp, err));
    REQUIRE(*bad_resp.find("ok")->as_bool() == false);

    server.stop();
    REQUIRE(!server.is_running());
    REQUIRE(!std::filesystem::exists(sock_path));
}
