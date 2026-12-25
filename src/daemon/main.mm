#import <Carbon/Carbon.h>
#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>
#import <IOKit/hidsystem/IOHIDLib.h>

#include <iostream>
#include <string_view>

namespace {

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

void print_help() {
    std::cout << "typewriterd " << TYPEWRITERD_VERSION << "\n"
              << "Usage: typewriterd [options]\n"
              << "  --check-permissions  Print macOS Input Monitoring and Secure Input status\n"
              << "  --version            Print version\n"
              << "  --help               Show help\n";
}

}  // namespace

int main(int argc, char* argv[]) {
    @autoreleasepool {
        for (int i = 1; i < argc; ++i) {
            const std::string_view arg(argv[i]);
            if (arg == "--check-permissions") {
                print_permissions();
                return 0;
            }
            if (arg == "--version") {
                std::cout << "typewriterd " << TYPEWRITERD_VERSION << '\n';
                return 0;
            }
            if (arg == "--help" || arg == "-h") {
                print_help();
                return 0;
            }
        }

        print_help();
        return 0;
    }
}
