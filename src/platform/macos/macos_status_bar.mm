#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>
#import <ServiceManagement/ServiceManagement.h>

#include "platform/macos/macos_status_bar.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <utility>

namespace typewriter::macos {

struct MacOSStatusBar::Impl {
    StatusBarActions actions;
    NSStatusItem* status_item = nil;
    id menu_delegate = nil;
    std::atomic<bool> active{false};

    void update_button_appearance();
    void populate_menu(NSMenu* menu);
};

}  // namespace typewriter::macos

@interface TypewriterStatusMenuDelegate : NSObject <NSMenuDelegate>
@property(nonatomic, assign) void* implPtr;
- (void)handleTogglePause:(id)sender;
- (void)handleSelectPack:(NSMenuItem*)sender;
- (void)handleSetVolume:(NSMenuItem*)sender;
- (void)handleTestKey:(NSMenuItem*)sender;
- (void)handleToggleLoginItem:(id)sender;
- (void)handleOpenPermissions:(id)sender;
- (void)handleReload:(id)sender;
- (void)handleQuit:(id)sender;
@end

namespace {

NSImage* create_menubar_keycap_image(bool dimmed_with_slash) {
    NSImage* img = [NSImage imageWithSize:NSMakeSize(18.0, 18.0)
                                  flipped:NO
                           drawingHandler:^BOOL(NSRect /*dstRect*/) {
        NSColor* stroke_color = [NSColor blackColor];
        [stroke_color setStroke];
        [stroke_color setFill];

        // Outer keycap base
        NSBezierPath* outer = [NSBezierPath bezierPathWithRoundedRect:NSMakeRect(2.0, 2.5, 14.0, 12.5)
                                                              xRadius:2.6
                                                              yRadius:2.6];
        outer.lineWidth = 1.4;
        [outer stroke];

        // Sculpted top keycap face
        NSBezierPath* inner = [NSBezierPath bezierPathWithRoundedRect:NSMakeRect(4.2, 5.2, 9.6, 7.6)
                                                              xRadius:1.6
                                                              yRadius:1.6];
        inner.lineWidth = 1.1;
        [inner stroke];

        // Subtle acoustic wave arc at upper-right
        NSBezierPath* wave1 = [NSBezierPath bezierPath];
        [wave1 appendBezierPathWithArcWithCenter:NSMakePoint(12.8, 12.6)
                                          radius:2.8
                                      startAngle:12.0
                                        endAngle:78.0];
        wave1.lineWidth = 1.15;
        wave1.lineCapStyle = NSLineCapStyleRound;
        [wave1 stroke];

        NSBezierPath* wave2 = [NSBezierPath bezierPath];
        [wave2 appendBezierPathWithArcWithCenter:NSMakePoint(12.8, 12.6)
                                          radius:4.7
                                      startAngle:12.0
                                        endAngle:78.0];
        wave2.lineWidth = 1.1;
        wave2.lineCapStyle = NSLineCapStyleRound;
        [wave2 stroke];

        if (dimmed_with_slash) {
            NSBezierPath* slash = [NSBezierPath bezierPath];
            [slash moveToPoint:NSMakePoint(2.5, 2.0)];
            [slash lineToPoint:NSMakePoint(15.5, 15.5)];
            slash.lineWidth = 1.7;
            slash.lineCapStyle = NSLineCapStyleRound;
            [slash stroke];
        }
        return YES;
    }];
    [img setTemplate:YES];
    return img;
}

NSString* display_title_for_pack(const std::string& pack) {
    if (pack == "buckling") return @"Buckling Spring (IBM Model M)";
    if (pack == "buckling-dsp") return @"Buckling Spring (Built-in DSP)";
    if (pack == "typewriter") return @"Typewriter (Built-in DSP)";
    return [NSString stringWithUTF8String:pack.c_str()];
}

}  // namespace

@implementation TypewriterStatusMenuDelegate

- (typewriter::macos::MacOSStatusBar::Impl*)cppImpl {
    return static_cast<typewriter::macos::MacOSStatusBar::Impl*>(self.implPtr);
}

- (void)menuNeedsUpdate:(NSMenu*)menu {
    auto* impl = [self cppImpl];
    if (impl && impl->active.load(std::memory_order_acquire)) {
        impl->populate_menu(menu);
    }
}

- (void)handleTogglePause:(id)sender {
    (void)sender;
    auto* impl = [self cppImpl];
    if (impl && impl->actions.toggle_pause) {
        impl->actions.toggle_pause();
    }
}

- (void)handleSelectPack:(NSMenuItem*)sender {
    auto* impl = [self cppImpl];
    if (!impl || !impl->actions.select_pack) {
        return;
    }
    NSString* pack = sender.representedObject;
    if ([pack isKindOfClass:[NSString class]]) {
        impl->actions.select_pack(std::string(pack.UTF8String));
    }
}

- (void)handleSetVolume:(NSMenuItem*)sender {
    auto* impl = [self cppImpl];
    if (impl && impl->actions.set_volume_pct) {
        impl->actions.set_volume_pct(static_cast<int>(sender.tag));
    }
}

- (void)handleTestKey:(NSMenuItem*)sender {
    auto* impl = [self cppImpl];
    if (!impl || !impl->actions.test_key) {
        return;
    }
    NSString* cat = sender.representedObject;
    if ([cat isKindOfClass:[NSString class]]) {
        impl->actions.test_key(std::string(cat.UTF8String));
    }
}

- (void)handleOpenPermissions:(id)sender {
    (void)sender;
    NSURL* url = [NSURL URLWithString:
        @"x-apple.systempreferences:com.apple.preference.security?Privacy_ListenEvent"];
    if (url) {
        [[NSWorkspace sharedWorkspace] openURL:url];
    }
}

- (void)handleToggleLoginItem:(id)sender {
    (void)sender;
    if (@available(macOS 13.0, *)) {
        SMAppService* service = [SMAppService mainAppService];
        const SMAppServiceStatus st = service.status;
        NSError* err = nil;
        if (st == SMAppServiceStatusEnabled) {
            (void)[service unregisterAndReturnError:&err];
        } else if (st == SMAppServiceStatusRequiresApproval) {
            [SMAppService openSystemSettingsLoginItems];
        } else {
            if (![service registerAndReturnError:&err]) {
                if (service.status == SMAppServiceStatusRequiresApproval) {
                    [SMAppService openSystemSettingsLoginItems];
                }
            }
        }
    }
}

- (void)handleReload:(id)sender {
    (void)sender;
    auto* impl = [self cppImpl];
    if (impl && impl->actions.reload_config) {
        impl->actions.reload_config();
    }
}

- (void)handleQuit:(id)sender {
    (void)sender;
    auto* impl = [self cppImpl];
    if (impl && impl->actions.quit_app) {
        impl->actions.quit_app();
    }
}

@end

namespace typewriter::macos {

void MacOSStatusBar::Impl::update_button_appearance() {
    if (!status_item || !active.load(std::memory_order_acquire)) {
        return;
    }
    const StatusBarSnapshot snap = actions.get_snapshot ? actions.get_snapshot()
                                                        : StatusBarSnapshot{};
    const bool muted_or_paused = !snap.enabled || snap.paused || snap.volume_pct == 0;
    NSStatusBarButton* button = status_item.button;
    if (!button) {
        return;
    }
    button.image = create_menubar_keycap_image(muted_or_paused);
    button.appearsDisabled = muted_or_paused || !snap.cg_granted;

    if (!snap.cg_granted) {
        button.toolTip = @"TypewriterDaemon — Input Monitoring Permission Required";
    } else if (snap.secure_input) {
        button.toolTip = @"TypewriterDaemon — Paused by macOS Secure Input";
    } else if (muted_or_paused) {
        button.toolTip = @"TypewriterDaemon (Paused)";
    } else {
        button.toolTip = [NSString stringWithFormat:@"TypewriterDaemon (%s, %d%%)",
                                                    snap.active_pack.c_str(),
                                                    snap.volume_pct];
    }
}

void MacOSStatusBar::Impl::populate_menu(NSMenu* menu) {
    [menu removeAllItems];
    const StatusBarSnapshot snap = actions.get_snapshot ? actions.get_snapshot()
                                                        : StatusBarSnapshot{};

    NSString* state_label = @"Active";
    if (!snap.cg_granted) {
        state_label = @"Input Monitoring Required";
    } else if (snap.secure_input) {
        state_label = @"Paused (Secure Input)";
    } else if (!snap.enabled) {
        state_label = @"Disabled";
    } else if (snap.paused) {
        state_label = @"Paused";
    }

    NSString* header_title = [NSString stringWithFormat:@"TypewriterDaemon %s — %@",
                                                        snap.version.c_str(),
                                                        state_label];
    NSMenuItem* header = [[NSMenuItem alloc] initWithTitle:header_title
                                                    action:nil
                                             keyEquivalent:@""];
    header.enabled = NO;
    [menu addItem:header];

    NSMenuItem* toggle_item = [[NSMenuItem alloc]
        initWithTitle:(snap.paused ? @"Resume Sound" : @"Pause Sound")
               action:@selector(handleTogglePause:)
        keyEquivalent:@""];
    toggle_item.target = menu_delegate;
    [menu addItem:toggle_item];

    [menu addItem:[NSMenuItem separatorItem]];

    // Sound Pack submenu
    NSMenuItem* pack_root = [[NSMenuItem alloc] initWithTitle:@"Sound Pack"
                                                       action:nil
                                                keyEquivalent:@""];
    NSMenu* pack_menu = [[NSMenu alloc] initWithTitle:@"Sound Pack"];
    std::vector<std::string> packs = {"buckling", "buckling-dsp", "typewriter"};
    for (const auto& p : snap.available_packs) {
        if (std::find(packs.begin(), packs.end(), p) == packs.end()) {
            packs.push_back(p);
        }
    }
    for (const auto& p : packs) {
        NSMenuItem* item = [[NSMenuItem alloc] initWithTitle:display_title_for_pack(p)
                                                      action:@selector(handleSelectPack:)
                                               keyEquivalent:@""];
        item.target = menu_delegate;
        item.representedObject = [NSString stringWithUTF8String:p.c_str()];
        if (p == snap.active_pack) {
            item.state = NSControlStateValueOn;
        }
        [pack_menu addItem:item];
    }
    pack_root.submenu = pack_menu;
    [menu addItem:pack_root];

    // Volume submenu
    NSMenuItem* vol_root = [[NSMenuItem alloc]
        initWithTitle:[NSString stringWithFormat:@"Volume (%d%%)", snap.volume_pct]
               action:nil
        keyEquivalent:@""];
    NSMenu* vol_menu = [[NSMenu alloc] initWithTitle:@"Volume"];
    const int presets[] = {100, 80, 60, 40, 20, 0};
    int closest_preset = presets[0];
    int best_diff = std::abs(snap.volume_pct - presets[0]);
    for (int v : presets) {
        if (std::abs(snap.volume_pct - v) < best_diff) {
            best_diff = std::abs(snap.volume_pct - v);
            closest_preset = v;
        }
    }
    for (int v : presets) {
        NSString* title = (v == 0) ? @"0% (Mute)"
                                   : [NSString stringWithFormat:@"%d%%", v];
        NSMenuItem* item = [[NSMenuItem alloc] initWithTitle:title
                                                      action:@selector(handleSetVolume:)
                                               keyEquivalent:@""];
        item.target = menu_delegate;
        item.tag = v;
        if (v == closest_preset) {
            item.state = NSControlStateValueOn;
        }
        [vol_menu addItem:item];
    }
    vol_root.submenu = vol_menu;
    [menu addItem:vol_root];

    // Test Sound submenu
    NSMenuItem* test_root = [[NSMenuItem alloc] initWithTitle:@"Test Sound"
                                                       action:nil
                                                keyEquivalent:@""];
    NSMenu* test_menu = [[NSMenu alloc] initWithTitle:@"Test Sound"];
    struct TestChoice {
        const char* title;
        const char* category;
    };
    const TestChoice tests[] = {
        {"Normal Key", "normal"},
        {"Spacebar", "space"},
        {"Return", "return"},
    };
    for (const auto& t : tests) {
        NSMenuItem* item = [[NSMenuItem alloc]
            initWithTitle:[NSString stringWithUTF8String:t.title]
                   action:@selector(handleTestKey:)
            keyEquivalent:@""];
        item.target = menu_delegate;
        item.representedObject = [NSString stringWithUTF8String:t.category];
        [test_menu addItem:item];
    }
    test_root.submenu = test_menu;
    [menu addItem:test_root];

    [menu addItem:[NSMenuItem separatorItem]];

    if (@available(macOS 13.0, *)) {
        SMAppService* service = [SMAppService mainAppService];
        const SMAppServiceStatus st = service.status;
        NSString* login_title = (st == SMAppServiceStatusRequiresApproval)
                                    ? @"Launch at Login (Approve in Settings...)"
                                    : @"Launch at Login";
        NSMenuItem* login_item = [[NSMenuItem alloc] initWithTitle:login_title
                                                            action:@selector(handleToggleLoginItem:)
                                                     keyEquivalent:@""];
        login_item.target = menu_delegate;
        if (st == SMAppServiceStatusEnabled) {
            login_item.state = NSControlStateValueOn;
        }
        [menu addItem:login_item];
    }

    NSMenuItem* perm_item = [[NSMenuItem alloc]
        initWithTitle:(snap.cg_granted ? @"Input Monitoring Settings..."
                                       : @"Grant Input Monitoring Permission...")
               action:@selector(handleOpenPermissions:)
        keyEquivalent:@""];
    perm_item.target = menu_delegate;
    [menu addItem:perm_item];

    NSMenuItem* reload_item = [[NSMenuItem alloc] initWithTitle:@"Reload Configuration"
                                                         action:@selector(handleReload:)
                                                  keyEquivalent:@""];
    reload_item.target = menu_delegate;
    [menu addItem:reload_item];

    [menu addItem:[NSMenuItem separatorItem]];

    NSMenuItem* quit_item = [[NSMenuItem alloc] initWithTitle:@"Quit TypewriterDaemon"
                                                       action:@selector(handleQuit:)
                                                keyEquivalent:@""];
    quit_item.target = menu_delegate;
    [menu addItem:quit_item];
}

MacOSStatusBar::MacOSStatusBar() : impl_(std::make_shared<Impl>()) {}

MacOSStatusBar::~MacOSStatusBar() {
    stop();
}

void MacOSStatusBar::start(StatusBarActions actions) {
    auto impl = impl_;
    impl->actions = std::move(actions);
    impl->active.store(true, std::memory_order_release);

    auto setup = ^{
        if (!impl->active.load(std::memory_order_acquire) || impl->status_item) {
            return;
        }
        TypewriterStatusMenuDelegate* del = [[TypewriterStatusMenuDelegate alloc] init];
        del.implPtr = impl.get();
        impl->menu_delegate = del;

        NSStatusItem* item =
            [[NSStatusBar systemStatusBar] statusItemWithLength:NSSquareStatusItemLength];
        NSMenu* menu = [[NSMenu alloc] initWithTitle:@"TypewriterDaemon"];
        menu.delegate = del;
        item.menu = menu;
        impl->status_item = item;
        impl->update_button_appearance();
    };

    if ([NSThread isMainThread]) {
        setup();
    } else {
        dispatch_sync(dispatch_get_main_queue(), setup);
    }
}

void MacOSStatusBar::refresh() {
    auto impl = impl_;
    if (!impl->active.load(std::memory_order_acquire)) {
        return;
    }
    dispatch_async(dispatch_get_main_queue(), ^{
        if (impl->active.load(std::memory_order_acquire)) {
            impl->update_button_appearance();
        }
    });
}

void MacOSStatusBar::stop() {
    auto impl = impl_;
    if (!impl->active.exchange(false, std::memory_order_acq_rel)) {
        return;
    }
    auto teardown = ^{
        if (impl->status_item) {
            impl->status_item.menu.delegate = nil;
            [[NSStatusBar systemStatusBar] removeStatusItem:impl->status_item];
            impl->status_item = nil;
        }
        if (impl->menu_delegate) {
            ((TypewriterStatusMenuDelegate*)impl->menu_delegate).implPtr = nullptr;
            impl->menu_delegate = nil;
        }
    };
    if ([NSThread isMainThread]) {
        teardown();
    } else {
        dispatch_sync(dispatch_get_main_queue(), teardown);
    }
}

}  // namespace typewriter::macos
