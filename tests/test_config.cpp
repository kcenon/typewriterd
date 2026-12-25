#include "test_framework.hpp"
#include "typewriter/core/config.hpp"
#include "typewriter/core/json.hpp"

#include <cmath>
#include <filesystem>

TEST_CASE("JsonValue parse and dump round-trip") {
    const std::string raw =
        R"({"flag":true,"empty":null,"num":42.5,"text":"hello\n\"world\"\u0041","arr":[1,"two",false]})";
    typewriter::JsonValue val;
    std::string err;
    REQUIRE(typewriter::JsonValue::parse(raw, val, err));
    REQUIRE(val.is_object());
    REQUIRE(*val.find("flag")->as_bool() == true);
    REQUIRE(val.find("empty")->is_null());
    REQUIRE(std::abs(*val.find("num")->as_number() - 42.5) < 1e-9);
    REQUIRE(*val.find("text")->as_string() == "hello\n\"world\"A");
    REQUIRE(val.find("arr")->as_array()->size() == 3);

    typewriter::JsonValue reparsed;
    REQUIRE(typewriter::JsonValue::parse(val.dump(true), reparsed, err));
    REQUIRE(*reparsed.find("text")->as_string() == "hello\n\"world\"A");

    typewriter::JsonValue bad;
    REQUIRE(!typewriter::JsonValue::parse("{bad", bad, err));
}

TEST_CASE("Config save load and clamping") {
    const std::filesystem::path cfg_path =
        std::filesystem::path(TYPEWRITERD_TEST_BUILD_DIR) / "test_config.json";
    std::error_code ec;
    std::filesystem::remove(cfg_path, ec);

    typewriter::Config defaults;
    REQUIRE(defaults.pack_name == "buckling");
    REQUIRE(std::abs(defaults.key_up_gain - 0.80f) < 1e-6f);
    REQUIRE(defaults.margin_bell_mode == typewriter::MarginBellMode::Off);

    typewriter::Config cfg;
    cfg.volume = 3.5f;  // should clamp to 1.0
    cfg.pack_name = "vintage";
    cfg.margin_bell_mode = typewriter::MarginBellMode::OnReturn;
    cfg.margin_bell_column = 1000;  // should clamp to 240
    cfg.idle_timeout_ms = 2500;

    std::string err;
    REQUIRE(typewriter::save_config_file(cfg_path, cfg, err));

    typewriter::Config loaded;
    REQUIRE(typewriter::load_config_file(cfg_path, loaded, err));
    REQUIRE(std::abs(loaded.volume - 1.0f) < 1e-6f);
    REQUIRE(loaded.pack_name == "vintage");
    REQUIRE(loaded.margin_bell_mode == typewriter::MarginBellMode::OnReturn);
    REQUIRE(loaded.margin_bell_column == 240u);
    REQUIRE(loaded.idle_timeout_ms == 2500u);

    std::filesystem::remove(cfg_path, ec);
}
