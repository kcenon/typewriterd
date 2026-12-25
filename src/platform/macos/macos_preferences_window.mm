#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>

#include "platform/macos/macos_l10n.hpp"
#include "platform/macos/macos_preferences_window.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <sstream>
#include <tuple>
#include <vector>

namespace {

void activate_app_foreground() {
    if (@available(macOS 14.0, *)) {
        [NSApp activate];
    } else {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        [NSApp activateIgnoringOtherApps:YES];
#pragma clang diagnostic pop
    }
}

std::tuple<int, int, int> parse_semver(const std::string& tag) {
    std::string s = tag;
    if (!s.empty() && (s[0] == 'v' || s[0] == 'V')) {
        s.erase(s.begin());
    }
    int maj = 0;
    int min = 0;
    int pat = 0;
    char dot = 0;
    std::istringstream ss(s);
    if (ss >> maj) {
        if (ss >> dot >> min) {
            (void)(ss >> dot >> pat);
        }
    }
    return {maj, min, pat};
}

}  // namespace

@interface TypewriterPreferencesController : NSObject
@property(nonatomic, assign) typewriter::Config currentCfg;
@property(nonatomic, copy) void (^onApply)(const typewriter::Config&, bool);
@property(nonatomic, copy) void (^onOpenPacks)(void);
@property(nonatomic, copy) void (^onCheckUpdates)(void);
@property(nonatomic, copy) void (^onReload)(void);

@property(nonatomic, strong) NSPopUpButton* packPopup;
@property(nonatomic, strong) NSSlider* volumeSlider;
@property(nonatomic, strong) NSTextField* volumeValLabel;
@property(nonatomic, strong) NSButton* keyUpCheck;
@property(nonatomic, strong) NSSlider* keyUpGainSlider;
@property(nonatomic, strong) NSTextField* keyUpGainLabel;
@property(nonatomic, strong) NSButton* repeatCheck;
@property(nonatomic, strong) NSSlider* repeatHzSlider;
@property(nonatomic, strong) NSTextField* repeatHzLabel;
@property(nonatomic, strong) NSSlider* panSlider;
@property(nonatomic, strong) NSTextField* panLabel;
@property(nonatomic, strong) NSSlider* velocitySlider;
@property(nonatomic, strong) NSTextField* velocityLabel;
@property(nonatomic, strong) NSSlider* resonanceSlider;
@property(nonatomic, strong) NSTextField* resonanceLabel;
@property(nonatomic, strong) NSButton* normalizeCheck;
@property(nonatomic, strong) NSPopUpButton* bellPopup;
@property(nonatomic, strong) NSTextField* marginColField;
@property(nonatomic, strong) NSPopUpButton* idlePopup;
@property(nonatomic, strong) NSButton* muteSpeakerCheck;
@property(nonatomic, strong) NSButton* muteMicCheck;
@property(nonatomic, strong) NSButton* hotkeyCheck;
@end

@implementation TypewriterPreferencesController

- (void)syncFromUI:(bool)saveToDisk {
    typewriter::Config cfg = self.currentCfg;
    if (self.packPopup.selectedItem.representedObject) {
        NSString* p = self.packPopup.selectedItem.representedObject;
        cfg.pack_name = std::string(p.UTF8String);
    }
    cfg.volume = static_cast<float>(self.volumeSlider.doubleValue / 100.0);
    cfg.key_up_enabled = (self.keyUpCheck.state == NSControlStateValueOn);
    cfg.key_up_gain = static_cast<float>(self.keyUpGainSlider.doubleValue / 100.0);
    cfg.auto_repeat_enabled = (self.repeatCheck.state == NSControlStateValueOn);
    cfg.max_repeat_hz = static_cast<float>(self.repeatHzSlider.integerValue);
    cfg.stereo_pan_strength = static_cast<float>(self.panSlider.doubleValue / 100.0);
    cfg.velocity_dynamics = static_cast<float>(self.velocitySlider.doubleValue / 100.0);
    cfg.room_resonance = static_cast<float>(self.resonanceSlider.doubleValue / 100.0);
    cfg.normalize_packs = (self.normalizeCheck.state == NSControlStateValueOn);
    const NSInteger bellIdx = self.bellPopup.indexOfSelectedItem;
    if (bellIdx == 1) {
        cfg.margin_bell_mode = typewriter::MarginBellMode::OnReturn;
    } else if (bellIdx == 2) {
        cfg.margin_bell_mode = typewriter::MarginBellMode::AtColumn;
    } else {
        cfg.margin_bell_mode = typewriter::MarginBellMode::Off;
    }
    const int colVal = self.marginColField.intValue;
    if (colVal >= 1 && colVal <= 240) {
        cfg.margin_bell_column = static_cast<uint32_t>(colVal);
    }
    cfg.idle_timeout_ms = static_cast<uint32_t>(self.idlePopup.selectedTag);
    cfg.mute_on_builtin_speaker = (self.muteSpeakerCheck.state == NSControlStateValueOn);
    cfg.mute_on_mic_active = (self.muteMicCheck.state == NSControlStateValueOn);
    cfg.toggle_hotkey_enabled = (self.hotkeyCheck.state == NSControlStateValueOn);
    typewriter::clamp_config(cfg);
    self.currentCfg = cfg;
    [self updateValueLabels];

    if (self.onApply) {
        self.onApply(cfg, saveToDisk);
    }
}

- (void)updateValueLabels {
    self.volumeValLabel.stringValue =
        [NSString stringWithFormat:@"%d%%", static_cast<int>(std::lround(self.volumeSlider.doubleValue))];
    self.keyUpGainLabel.stringValue =
        [NSString stringWithFormat:@"%d%%", static_cast<int>(std::lround(self.keyUpGainSlider.doubleValue))];
    self.repeatHzLabel.stringValue =
        [NSString stringWithFormat:@"%d Hz", static_cast<int>(self.repeatHzSlider.integerValue)];
    self.panLabel.stringValue =
        [NSString stringWithFormat:@"%d%%", static_cast<int>(std::lround(self.panSlider.doubleValue))];
    self.velocityLabel.stringValue =
        [NSString stringWithFormat:@"%d%%", static_cast<int>(std::lround(self.velocitySlider.doubleValue))];
    self.resonanceLabel.stringValue =
        [NSString stringWithFormat:@"%d%%", static_cast<int>(std::lround(self.resonanceSlider.doubleValue))];
}

- (void)handleControlChanged:(id)sender {
    (void)sender;
    [self syncFromUI:false];
}

- (void)handleSaveAndApply:(id)sender {
    (void)sender;
    [self syncFromUI:true];
}

- (void)handleOpenPacks:(id)sender {
    (void)sender;
    if (self.onOpenPacks) {
        self.onOpenPacks();
    }
}

- (void)handleCheckUpdates:(id)sender {
    (void)sender;
    if (self.onCheckUpdates) {
        self.onCheckUpdates();
    }
}

- (void)handleReload:(id)sender {
    (void)sender;
    if (self.onReload) {
        self.onReload();
    }
}

@end

namespace typewriter::macos {

struct MacOSPreferencesWindow::Impl {
    NSWindow* window = nil;
    TypewriterPreferencesController* controller = nil;
};

MacOSPreferencesWindow::MacOSPreferencesWindow() : impl_(std::make_shared<Impl>()) {}

MacOSPreferencesWindow::~MacOSPreferencesWindow() {
    close();
}

void MacOSPreferencesWindow::show(const PreferencesSnapshot& snapshot,
                                  PreferencesCallbacks callbacks) {
    auto impl = impl_;
    auto build_and_show = ^{
        if (impl->window) {
            [impl->window close];
            impl->window = nil;
        }
        impl->controller = [[TypewriterPreferencesController alloc] init];
        impl->controller.currentCfg = snapshot.cfg;
        impl->controller.onApply = ^(const Config& next_cfg, bool save_disk) {
            if (callbacks.apply_config) {
                callbacks.apply_config(next_cfg, save_disk);
            }
        };
        impl->controller.onOpenPacks = ^{
            if (callbacks.open_packs_folder) {
                callbacks.open_packs_folder();
            }
        };
        impl->controller.onCheckUpdates = ^{
            if (callbacks.check_updates) {
                callbacks.check_updates();
            }
        };
        impl->controller.onReload = ^{
            if (callbacks.reload_config) {
                callbacks.reload_config();
            }
        };

        const CGFloat winW = 540.0;
        const CGFloat winH = 560.0;
        NSWindow* win = [[NSWindow alloc]
            initWithContentRect:NSMakeRect(0, 0, winW, winH)
                      styleMask:(NSWindowStyleMaskTitled | NSWindowStyleMaskClosable)
                        backing:NSBackingStoreBuffered
                          defer:NO];
        win.title = l10n("prefs.title");
        win.releasedWhenClosed = NO;

        NSView* root = win.contentView;
        TypewriterPreferencesController* ctrl = impl->controller;

        auto make_label = ^(NSString* text, NSRect frame, NSTextAlignment align) {
            NSTextField* tf = [NSTextField labelWithString:text];
            tf.frame = frame;
            tf.alignment = align;
            tf.font = [NSFont systemFontOfSize:12.5];
            [root addSubview:tf];
            return tf;
        };

        auto add_slider_row = ^(NSString* title, CGFloat y, double minV, double maxV, double curV,
                                NSSlider** outSlider, NSTextField** outVal) {
            make_label(title, NSMakeRect(22, y + 2, 185, 20), NSTextAlignmentRight);
            NSSlider* s = [NSSlider sliderWithValue:curV
                                           minValue:minV
                                           maxValue:maxV
                                             target:ctrl
                                             action:@selector(handleControlChanged:)];
            s.frame = NSMakeRect(216, y, 232, 22);
            s.continuous = YES;
            [root addSubview:s];
            NSTextField* val = make_label(@"", NSMakeRect(456, y + 2, 62, 20), NSTextAlignmentLeft);
            *outSlider = s;
            *outVal = val;
        };

        CGFloat y = winH - 44.0;

        // Sound Pack row
        make_label(l10n("prefs.pack"), NSMakeRect(22, y + 3, 185, 20), NSTextAlignmentRight);
        NSPopUpButton* packPop = [[NSPopUpButton alloc] initWithFrame:NSMakeRect(216, y, 290, 26)
                                                            pullsDown:NO];
        std::vector<std::string> packs = {
            "buckling", "buckling-dsp", "typewriter", "topre", "linear", "mx-blue"};
        for (const auto& p : snapshot.available_packs) {
            if (std::find(packs.begin(), packs.end(), p) == packs.end()) {
                packs.push_back(p);
            }
        }
        NSInteger selectedIdx = 0;
        for (size_t i = 0; i < packs.size(); ++i) {
            const std::string& p = packs[i];
            NSString* title = [NSString stringWithUTF8String:p.c_str()];
            if (p == "buckling") title = @"Buckling Spring (IBM Model M)";
            else if (p == "buckling-dsp") title = @"Buckling Spring (Built-in DSP)";
            else if (p == "typewriter") title = @"Typewriter (Built-in DSP)";
            else if (p == "topre") title = @"Topre Electro-Capacitive (DSP)";
            else if (p == "linear") title = @"Creamy Linear (DSP)";
            else if (p == "mx-blue") title = @"MX Blue Clicky (DSP)";
            [packPop addItemWithTitle:title];
            packPop.lastItem.representedObject = [NSString stringWithUTF8String:p.c_str()];
            if (p == snapshot.cfg.pack_name) {
                selectedIdx = static_cast<NSInteger>(i);
            }
        }
        [packPop selectItemAtIndex:selectedIdx];
        packPop.target = ctrl;
        packPop.action = @selector(handleControlChanged:);
        [root addSubview:packPop];
        ctrl.packPopup = packPop;

        y -= 36.0;
        NSSlider* sPtr = nil;
        NSTextField* lPtr = nil;
        add_slider_row(l10n("prefs.volume"), y, 0.0, 100.0, snapshot.cfg.volume * 100.0, &sPtr, &lPtr);
        ctrl.volumeSlider = sPtr;
        ctrl.volumeValLabel = lPtr;

        y -= 32.0;
        NSButton* keyUpChk = [NSButton checkboxWithTitle:l10n("prefs.keyup")
                                                  target:ctrl
                                                  action:@selector(handleControlChanged:)];
        keyUpChk.frame = NSMakeRect(216, y, 290, 22);
        keyUpChk.state = snapshot.cfg.key_up_enabled ? NSControlStateValueOn : NSControlStateValueOff;
        [root addSubview:keyUpChk];
        ctrl.keyUpCheck = keyUpChk;

        y -= 30.0;
        add_slider_row(l10n("prefs.keyup_gain"), y, 0.0, 150.0, snapshot.cfg.key_up_gain * 100.0, &sPtr, &lPtr);
        ctrl.keyUpGainSlider = sPtr;
        ctrl.keyUpGainLabel = lPtr;

        y -= 32.0;
        NSButton* repChk = [NSButton checkboxWithTitle:l10n("prefs.repeat")
                                                target:ctrl
                                                action:@selector(handleControlChanged:)];
        repChk.frame = NSMakeRect(216, y, 290, 22);
        repChk.state = snapshot.cfg.auto_repeat_enabled ? NSControlStateValueOn : NSControlStateValueOff;
        [root addSubview:repChk];
        ctrl.repeatCheck = repChk;

        y -= 30.0;
        add_slider_row(l10n("prefs.repeat_hz"), y, 5.0, 100.0, snapshot.cfg.max_repeat_hz, &sPtr, &lPtr);
        ctrl.repeatHzSlider = sPtr;
        ctrl.repeatHzLabel = lPtr;

        y -= 32.0;
        add_slider_row(l10n("prefs.pan"), y, 0.0, 100.0, snapshot.cfg.stereo_pan_strength * 100.0, &sPtr, &lPtr);
        ctrl.panSlider = sPtr;
        ctrl.panLabel = lPtr;

        y -= 32.0;
        add_slider_row(l10n("prefs.velocity"), y, 0.0, 100.0, snapshot.cfg.velocity_dynamics * 100.0, &sPtr, &lPtr);
        ctrl.velocitySlider = sPtr;
        ctrl.velocityLabel = lPtr;

        y -= 32.0;
        add_slider_row(l10n("prefs.resonance"), y, 0.0, 100.0, snapshot.cfg.room_resonance * 100.0, &sPtr, &lPtr);
        ctrl.resonanceSlider = sPtr;
        ctrl.resonanceLabel = lPtr;

        y -= 32.0;
        NSButton* normChk = [NSButton checkboxWithTitle:l10n("prefs.normalize")
                                                 target:ctrl
                                                 action:@selector(handleControlChanged:)];
        normChk.frame = NSMakeRect(216, y, 290, 22);
        normChk.state = snapshot.cfg.normalize_packs ? NSControlStateValueOn : NSControlStateValueOff;
        [root addSubview:normChk];
        ctrl.normalizeCheck = normChk;

        y -= 36.0;
        make_label(l10n("prefs.bell"), NSMakeRect(22, y + 3, 185, 20), NSTextAlignmentRight);
        NSPopUpButton* bellPop = [[NSPopUpButton alloc] initWithFrame:NSMakeRect(216, y, 140, 26)
                                                            pullsDown:NO];
        [bellPop addItemsWithTitles:@[@"Off", @"On Return", @"At Column"]];
        if (snapshot.cfg.margin_bell_mode == MarginBellMode::OnReturn) [bellPop selectItemAtIndex:1];
        else if (snapshot.cfg.margin_bell_mode == MarginBellMode::AtColumn) [bellPop selectItemAtIndex:2];
        else [bellPop selectItemAtIndex:0];
        bellPop.target = ctrl;
        bellPop.action = @selector(handleControlChanged:);
        [root addSubview:bellPop];
        ctrl.bellPopup = bellPop;

        make_label(l10n("prefs.margin_col"), NSMakeRect(362, y + 3, 62, 20), NSTextAlignmentRight);
        NSTextField* colTf = [NSTextField textFieldWithString:
            [NSString stringWithFormat:@"%u", snapshot.cfg.margin_bell_column]];
        colTf.frame = NSMakeRect(430, y + 2, 58, 22);
        [root addSubview:colTf];
        ctrl.marginColField = colTf;

        y -= 34.0;
        make_label(l10n("prefs.idle"), NSMakeRect(22, y + 3, 185, 20), NSTextAlignmentRight);
        NSPopUpButton* idlePop = [[NSPopUpButton alloc] initWithFrame:NSMakeRect(216, y, 160, 26)
                                                            pullsDown:NO];
        struct IdleChoice { NSString* label; NSInteger ms; };
        const IdleChoice idleChoices[] = {
            {@"5 sec", 5000}, {@"15 sec", 15000}, {@"30 sec", 30000}, {@"60 sec", 60000}, {@"Off", 0}
        };
        NSInteger bestIdleIdx = 1;
        uint32_t bestDiff = UINT32_MAX;
        for (size_t i = 0; i < 5; ++i) {
            [idlePop addItemWithTitle:idleChoices[i].label];
            idlePop.lastItem.tag = idleChoices[i].ms;
            const uint32_t d = static_cast<uint32_t>(
                std::abs(static_cast<int>(snapshot.cfg.idle_timeout_ms) -
                         static_cast<int>(idleChoices[i].ms)));
            if (d < bestDiff) {
                bestDiff = d;
                bestIdleIdx = static_cast<NSInteger>(i);
            }
        }
        [idlePop selectItemAtIndex:bestIdleIdx];
        idlePop.target = ctrl;
        idlePop.action = @selector(handleControlChanged:);
        [root addSubview:idlePop];
        ctrl.idlePopup = idlePop;

        y -= 34.0;
        NSButton* spkChk = [NSButton checkboxWithTitle:l10n("menu.auto_mute_speaker")
                                                target:ctrl
                                                action:@selector(handleControlChanged:)];
        spkChk.frame = NSMakeRect(216, y, 300, 22);
        spkChk.state = snapshot.cfg.mute_on_builtin_speaker ? NSControlStateValueOn : NSControlStateValueOff;
        [root addSubview:spkChk];
        ctrl.muteSpeakerCheck = spkChk;

        y -= 26.0;
        NSButton* micChk = [NSButton checkboxWithTitle:l10n("menu.auto_mute_mic")
                                                target:ctrl
                                                action:@selector(handleControlChanged:)];
        micChk.frame = NSMakeRect(216, y, 300, 22);
        micChk.state = snapshot.cfg.mute_on_mic_active ? NSControlStateValueOn : NSControlStateValueOff;
        [root addSubview:micChk];
        ctrl.muteMicCheck = micChk;

        y -= 26.0;
        NSButton* hotChk = [NSButton checkboxWithTitle:l10n("prefs.hotkey")
                                                target:ctrl
                                                action:@selector(handleControlChanged:)];
        hotChk.frame = NSMakeRect(216, y, 300, 22);
        hotChk.state = snapshot.cfg.toggle_hotkey_enabled ? NSControlStateValueOn : NSControlStateValueOff;
        [root addSubview:hotChk];
        ctrl.hotkeyCheck = hotChk;

        // Bottom action buttons
        NSButton* packsBtn = [NSButton buttonWithTitle:l10n("prefs.open_packs")
                                                target:ctrl
                                                action:@selector(handleOpenPacks:)];
        packsBtn.frame = NSMakeRect(20, 16, 130, 30);
        [root addSubview:packsBtn];

        NSButton* updBtn = [NSButton buttonWithTitle:l10n("prefs.updates")
                                              target:ctrl
                                              action:@selector(handleCheckUpdates:)];
        updBtn.frame = NSMakeRect(156, 16, 145, 30);
        [root addSubview:updBtn];

        NSButton* relBtn = [NSButton buttonWithTitle:l10n("prefs.reload")
                                              target:ctrl
                                              action:@selector(handleReload:)];
        relBtn.frame = NSMakeRect(308, 16, 108, 30);
        [root addSubview:relBtn];

        NSButton* saveBtn = [NSButton buttonWithTitle:l10n("prefs.save")
                                               target:ctrl
                                               action:@selector(handleSaveAndApply:)];
        saveBtn.frame = NSMakeRect(422, 16, 100, 30);
        saveBtn.keyEquivalent = @"\r";
        [root addSubview:saveBtn];

        [ctrl updateValueLabels];
        impl->window = win;
        [win center];
        activate_app_foreground();
        [win makeKeyAndOrderFront:nil];
    };

    if ([NSThread isMainThread]) {
        build_and_show();
    } else {
        dispatch_async(dispatch_get_main_queue(), build_and_show);
    }
}

void MacOSPreferencesWindow::close() {
    auto impl = impl_;
    auto teardown = ^{
        if (impl->window) {
            [impl->window close];
            impl->window = nil;
        }
        impl->controller = nil;
    };
    if ([NSThread isMainThread]) {
        teardown();
    } else {
        dispatch_async(dispatch_get_main_queue(), teardown);
    }
}

void check_for_updates_async(const std::string& current_version) {
    NSURL* apiUrl = [NSURL URLWithString:@"https://api.github.com/repos/kcenon/typewriterd/releases/latest"];
    NSMutableURLRequest* req = [NSMutableURLRequest requestWithURL:apiUrl];
    req.timeoutInterval = 8.0;
    [req setValue:@"application/vnd.github+json" forHTTPHeaderField:@"Accept"];
    [req setValue:[NSString stringWithFormat:@"typewriterd/%s", current_version.c_str()]
        forHTTPHeaderField:@"User-Agent"];

    [[[NSURLSession sharedSession] dataTaskWithRequest:req
        completionHandler:^(NSData* data, NSURLResponse* response, NSError* error) {
            NSString* tagName = nil;
            NSString* htmlUrl = @"https://github.com/kcenon/typewriterd/releases";
            if (!error && data &&
                [response isKindOfClass:[NSHTTPURLResponse class]] &&
                ((NSHTTPURLResponse*)response).statusCode == 200) {
                id json = [NSJSONSerialization JSONObjectWithData:data options:0 error:nil];
                if ([json isKindOfClass:[NSDictionary class]]) {
                    NSDictionary* dict = (NSDictionary*)json;
                    if ([dict[@"tag_name"] isKindOfClass:[NSString class]]) {
                        tagName = dict[@"tag_name"];
                    }
                    if ([dict[@"html_url"] isKindOfClass:[NSString class]]) {
                        htmlUrl = dict[@"html_url"];
                    }
                }
            }

            dispatch_async(dispatch_get_main_queue(), ^{
                activate_app_foreground();
                NSAlert* alert = [[NSAlert alloc] init];
                alert.messageText = l10n("update.title");
                if (!tagName) {
                    alert.informativeText = error
                        ? [NSString stringWithFormat:@"%@\n(%@)", l10n("update.failed"), error.localizedDescription]
                        : l10n("update.failed");
                    [alert addButtonWithTitle:l10n("update.ok")];
                    [alert runModal];
                    return;
                }
                const auto curVer = parse_semver(current_version);
                const auto latestVer = parse_semver(std::string(tagName.UTF8String));
                if (latestVer > curVer) {
                    alert.informativeText = [NSString stringWithFormat:@"%@: %@ (current v%s)",
                                             l10n("update.available"), tagName, current_version.c_str()];
                    [alert addButtonWithTitle:l10n("update.open")];
                    [alert addButtonWithTitle:l10n("prefs.close")];
                    if ([alert runModal] == NSAlertFirstButtonReturn) {
                        [[NSWorkspace sharedWorkspace] openURL:[NSURL URLWithString:htmlUrl]];
                    }
                } else {
                    alert.informativeText = [NSString stringWithFormat:@"%@ (v%s, latest %@)",
                                             l10n("update.up_to_date"), current_version.c_str(), tagName];
                    [alert addButtonWithTitle:l10n("update.ok")];
                    [alert runModal];
                }
            });
        }] resume];
}

}  // namespace typewriter::macos
