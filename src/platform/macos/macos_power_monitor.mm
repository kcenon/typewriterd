#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>

#include "platform/macos/macos_power_monitor.hpp"

namespace typewriter::macos {

struct MacOSPowerMonitor::Impl {
    Callback on_will_sleep;
    Callback on_did_wake;
    id<NSObject> will_sleep_observer = nil;
    id<NSObject> did_wake_observer = nil;
};

MacOSPowerMonitor::MacOSPowerMonitor() : impl_(std::make_unique<Impl>()) {}

MacOSPowerMonitor::~MacOSPowerMonitor() {
    stop();
}

void MacOSPowerMonitor::start(Callback on_will_sleep, Callback on_did_wake) {
    stop();
    impl_->on_will_sleep = std::move(on_will_sleep);
    impl_->on_did_wake = std::move(on_did_wake);

    NSNotificationCenter* nc = [[NSWorkspace sharedWorkspace] notificationCenter];
    Impl* raw = impl_.get();

    impl_->will_sleep_observer = [nc addObserverForName:NSWorkspaceWillSleepNotification
                                                 object:nil
                                                  queue:[NSOperationQueue mainQueue]
                                             usingBlock:^(NSNotification* /*note*/) {
        if (raw->on_will_sleep) {
            raw->on_will_sleep();
        }
    }];

    impl_->did_wake_observer = [nc addObserverForName:NSWorkspaceDidWakeNotification
                                               object:nil
                                                queue:[NSOperationQueue mainQueue]
                                           usingBlock:^(NSNotification* /*note*/) {
        if (raw->on_did_wake) {
            raw->on_did_wake();
        }
    }];
}

void MacOSPowerMonitor::stop() {
    if (!impl_) {
        return;
    }
    NSNotificationCenter* nc = [[NSWorkspace sharedWorkspace] notificationCenter];
    if (impl_->will_sleep_observer) {
        [nc removeObserver:impl_->will_sleep_observer];
        impl_->will_sleep_observer = nil;
    }
    if (impl_->did_wake_observer) {
        [nc removeObserver:impl_->did_wake_observer];
        impl_->did_wake_observer = nil;
    }
}

}  // namespace typewriter::macos
