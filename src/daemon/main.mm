#import <AppKit/AppKit.h>
#import <Carbon/Carbon.h>
#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>
#import <IOKit/hidsystem/IOHIDLib.h>
#import <dispatch/dispatch.h>

#include "platform/macos/macos_audio_backend.hpp"
#include "platform/macos/macos_config_watcher.hpp"
#include "platform/macos/macos_context_monitor.hpp"
#include "platform/macos/macos_input_backend.hpp"
#include "platform/macos/macos_power_monitor.hpp"
#include "platform/macos/macos_preferences_window.hpp"
#include "platform/macos/macos_status_bar.hpp"
#include "typewriter/core/path_utils.hpp"
#include "typewriter/daemon/daemon_runtime.hpp"

#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <iostream>
#include <string>
#include <string_view>
#include <sys/file.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace {

class InstanceLock {
public:
    enum class Status { Acquired, AlreadyLocked, Error };

    ~InstanceLock() {
        release();
    }

    Status acquire(const std::filesystem::path& lock_path, std::string& err) {
        std::error_code ec;
        if (!lock_path.parent_path().empty()) {
            std::filesystem::create_directories(lock_path.parent_path(), ec);
            if (ec) {
                err = "failed creating lock directory: " + ec.message();
                return Status::Error;
            }
        }
        fd_ = ::open(lock_path.c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
        if (fd_ < 0) {
            err = std::string("failed opening lock file: ") + std::strerror(errno);
            return Status::Error;
        }
        if (::flock(fd_, LOCK_EX | LOCK_NB) != 0) {
            const int saved = errno;
            ::close(fd_);
            fd_ = -1;
            if (saved == EWOULDBLOCK || saved == EAGAIN) {
                return Status::AlreadyLocked;
            }
            err = std::string("flock failed: ") + std::strerror(saved);
            return Status::Error;
        }
        return Status::Acquired;
    }

    void release() noexcept {
        if (fd_ >= 0) {
            (void)::flock(fd_, LOCK_UN);
            ::close(fd_);
            fd_ = -1;
        }
    }

private:
    int fd_ = -1;
};

const char* hid_access_to_string(IOHIDAccessType access) noexcept {
    switch (access) {
        case kIOHIDAccessTypeGranted:
            return "granted";
        case kIOHIDAccessTypeDenied:
            return "denied";
        case kIOHIDAccessTypeUnknown:
            return "unknown";
    }
    return "unknown";
}

void print_permissions() {
    const bool cg_listen = CGPreflightListenEventAccess();
    const IOHIDAccessType hid_listen = IOHIDCheckAccess(kIOHIDRequestTypeListenEvent);
    const bool secure_input = IsSecureEventInputEnabled();

    std::cout << "input_monitoring_cg=" << (cg_listen ? "granted" : "not_granted") << '\n'
              << "input_monitoring_hid=" << hid_access_to_string(hid_listen) << '\n'
              << "secure_event_input=" << (secure_input ? "active" : "inactive") << '\n';
}

std::filesystem::path bundled_packs_dir() {
    NSString* res_path = [[NSBundle mainBundle] resourcePath];
    if (!res_path || res_path.length == 0) {
        return {};
    }
    return typewriter::path_from_utf8(res_path.UTF8String) / "packs";
}

void print_help() {
    std::cout << "typewriterd " << TYPEWRITERD_VERSION << "\n"
              << "Usage: typewriterd [options]\n"
              << "  --check-permissions  Print macOS Input Monitoring and Secure Input status\n"
              << "  --self-test-audio    Run CoreAudio burst playback and auto-idle test\n"
              << "  --debug-events       Log key categories/actions (never characters)\n"
              << "  --config <path>      Use custom config.json path\n"
              << "  --socket <path>      Use custom control Unix socket path\n"
              << "  --foreground         Run in foreground (default behavior)\n"
              << "  --no-input           Run audio and IPC without opening global input taps\n"
              << "  --no-menubar         Run without the macOS menu bar status icon\n"
              << "  --version            Print version\n"
              << "  --help               Show help\n";
}

bool parse_args(int argc, char* argv[], typewriter::DaemonOptions& opts) {
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--check-permissions") {
            opts.check_permissions = true;
        } else if (arg == "--self-test-audio") {
            opts.self_test_audio = true;
        } else if (arg == "--debug-events") {
            opts.debug_events = true;
        } else if (arg == "--foreground") {
            opts.foreground = true;
        } else if (arg == "--no-input") {
            opts.no_input = true;
        } else if (arg == "--no-menubar") {
            opts.no_menubar = true;
        } else if (arg == "--config") {
            if (i + 1 >= argc) {
                std::cerr << "Error: --config requires a path\n";
                return false;
            }
            opts.config_path = typewriter::path_from_utf8(argv[++i]);
            opts.has_custom_config = true;
        } else if (arg == "--socket") {
            if (i + 1 >= argc) {
                std::cerr << "Error: --socket requires a path\n";
                return false;
            }
            opts.socket_path = typewriter::path_from_utf8(argv[++i]);
        } else if (arg == "--version") {
            std::cout << "typewriterd " << TYPEWRITERD_VERSION << '\n';
            std::exit(0);
        } else if (arg == "--help" || arg == "-h") {
            print_help();
            std::exit(0);
        } else {
            std::cerr << "Unknown option: " << arg << '\n';
            print_help();
            return false;
        }
    }
    return true;
}

}  // namespace

int main(int argc, char* argv[]) {
    @autoreleasepool {
        typewriter::DaemonOptions opts;
        if (!parse_args(argc, argv, opts)) {
            return 2;
        }
        if (opts.check_permissions) {
            print_permissions();
            return 0;
        }
        if (opts.self_test_audio) {
            typewriter::macos::MacOSAudioBackend audio;
            return typewriter::run_self_test_audio(audio, bundled_packs_dir());
        }

        InstanceLock instance_lock;
        if (!opts.no_input) {
            std::string lock_err;
            const auto lock_path =
                typewriter::path_from_utf8(typewriter::path_to_utf8(opts.socket_path) + ".lock");
            const auto lock_status = instance_lock.acquire(lock_path, lock_err);
            if (lock_status == InstanceLock::Status::AlreadyLocked) {
                std::cerr << "typewriterd is already running\n";
                return 0;
            }
            if (lock_status == InstanceLock::Status::Error) {
                std::cerr << "typewriterd lock error: " << lock_err << '\n';
                return 1;
            }
        }

        [NSApplication sharedApplication];
        const bool show_menubar = !opts.no_menubar && !opts.no_input;
        [NSApp setActivationPolicy:(show_menubar
                                        ? NSApplicationActivationPolicyAccessory
                                        : NSApplicationActivationPolicyProhibited)];

        typewriter::macos::MacOSAudioBackend audio;
        typewriter::macos::MacOSInputBackend input;
        typewriter::macos::MacOSContextMonitor context;
        typewriter::macos::MacOSConfigWatcher config_watcher;
        typewriter::macos::MacOSPowerMonitor power;
        typewriter::macos::MacOSStatusBar status_bar;
        typewriter::macos::MacOSPreferencesWindow prefs_window;

        typewriter::DaemonBackends backends{};
        backends.audio = &audio;
        backends.input = &input;
        backends.context = &context;
        backends.config_watcher = &config_watcher;
        backends.power = &power;
        backends.tray = &status_bar;
        backends.preferences = &prefs_window;

        typewriter::DaemonPlatformHooks hooks{};
        hooks.version = TYPEWRITERD_VERSION;
        hooks.post_main = [](std::function<void()> fn) {
            auto shared_fn = std::make_shared<std::function<void()>>(std::move(fn));
            dispatch_async(dispatch_get_main_queue(), ^{
                if (*shared_fn) {
                    (*shared_fn)();
                }
            });
        };
        hooks.post_delayed = [](uint32_t delay_ms, std::function<void()> fn) {
            auto shared_fn = std::make_shared<std::function<void()>>(std::move(fn));
            const dispatch_time_t when = dispatch_time(
                DISPATCH_TIME_NOW, static_cast<int64_t>(delay_ms) * NSEC_PER_MSEC);
            dispatch_after(when, dispatch_get_main_queue(), ^{
                if (*shared_fn) {
                    (*shared_fn)();
                }
            });
        };
        hooks.request_loop_stop = []() {
            dispatch_async(dispatch_get_main_queue(), ^{
                [NSApp stop:nil];
                NSEvent* wake_event = [NSEvent otherEventWithType:NSEventTypeApplicationDefined
                                                         location:NSMakePoint(0, 0)
                                                    modifierFlags:0
                                                        timestamp:0
                                                     windowNumber:0
                                                          context:nil
                                                          subtype:0
                                                            data1:0
                                                            data2:0];
                [NSApp postEvent:wake_event atStart:YES];
            });
        };
        hooks.bundled_packs_dir = []() { return bundled_packs_dir(); };
        hooks.enumerate_running_apps = []() {
            std::vector<std::pair<std::string, std::string>> result;
            for (NSRunningApplication* app in [[NSWorkspace sharedWorkspace] runningApplications]) {
                if (app.activationPolicy != NSApplicationActivationPolicyRegular ||
                    !app.bundleIdentifier ||
                    app.bundleIdentifier.length == 0) {
                    continue;
                }
                const std::string bid(app.bundleIdentifier.UTF8String);
                const std::string name =
                    app.localizedName ? std::string(app.localizedName.UTF8String) : bid;
                result.emplace_back(name, bid);
            }
            return result;
        };
        hooks.open_folder = [](const std::filesystem::path& dir) {
            const std::string utf8 = typewriter::path_to_utf8(dir);
            NSURL* url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:utf8.c_str()]];
            if (url) {
                [[NSWorkspace sharedWorkspace] openURL:url];
            }
        };
        hooks.check_updates = [](const std::string& ver) {
            typewriter::macos::check_for_updates_async(ver);
        };
        hooks.request_initial_input_permission = []() {
            if (!CGPreflightListenEventAccess()) {
                (void)CGRequestListenEventAccess();
            }
        };

        typewriter::DaemonRuntime runtime(opts, backends, std::move(hooks));
        std::string err;
        if (!runtime.start(err)) {
            std::cerr << "typewriterd failed to start: " << err << '\n';
            return 1;
        }

        if (show_menubar) {
            runtime.start_status_bar();
        }

        std::signal(SIGINT, SIG_IGN);
        std::signal(SIGTERM, SIG_IGN);

        typewriter::DaemonRuntime* runtime_ptr = &runtime;
        dispatch_source_t sigint_src = dispatch_source_create(
            DISPATCH_SOURCE_TYPE_SIGNAL, SIGINT, 0, dispatch_get_main_queue());
        dispatch_source_set_event_handler(sigint_src, ^{
            runtime_ptr->request_shutdown();
        });
        dispatch_resume(sigint_src);

        dispatch_source_t sigterm_src = dispatch_source_create(
            DISPATCH_SOURCE_TYPE_SIGNAL, SIGTERM, 0, dispatch_get_main_queue());
        dispatch_source_set_event_handler(sigterm_src, ^{
            runtime_ptr->request_shutdown();
        });
        dispatch_resume(sigterm_src);

        [NSApp run];

        dispatch_source_cancel(sigint_src);
        dispatch_source_cancel(sigterm_src);
        runtime.shutdown();
        return 0;
    }
}
