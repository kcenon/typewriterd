#import <AppKit/AppKit.h>
#import <Carbon/Carbon.h>
#import <Foundation/Foundation.h>

#include "platform/macos/macos_keycode_map.hpp"
#include "platform/macos/macos_l10n.hpp"
#include "platform/macos/macos_preferences_window.hpp"
#include "typewriter/audio/typewriter_synth.hpp"
#include "typewriter/core/hotkey.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <sstream>
#include <tuple>
#include <utility>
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

NSString* display_for_hotkey_string(const std::string& raw) {
    typewriter::HotkeySpec spec{};
    if (!typewriter::parse_hotkey(raw, spec) || !spec.valid()) {
        return @"None";
    }
    return [NSString stringWithUTF8String:typewriter::format_hotkey_display(spec).c_str()];
}

NSString* display_title_for_pack(const std::string& pack) {
    if (pack == "buckling") {
        return @"Buckling Spring (IBM Model M)";
    }
    for (const auto& desc : typewriter::builtin_dsp_packs()) {
        if (desc.id == pack) {
            const std::string label(desc.display_name);
            return [NSString stringWithUTF8String:label.c_str()];
        }
    }
    return [NSString stringWithUTF8String:pack.c_str()];
}

}  // namespace

@interface TypewriterPreferencesController
    : NSObject <NSWindowDelegate, NSTabViewDelegate, NSTableViewDataSource, NSTableViewDelegate>
@property(nonatomic, assign) typewriter::Config currentCfg;
@property(nonatomic, copy) void (^onApply)(const typewriter::Config&, bool);
@property(nonatomic, copy) void (^onOpenPacks)(void);
@property(nonatomic, copy) void (^onPreviewPack)(void);
@property(nonatomic, copy) bool (^onImportPack)(const std::string&, std::string&, std::string&);
@property(nonatomic, copy) void (^onCheckUpdates)(void);
@property(nonatomic, copy) void (^onReload)(void);
@property(nonatomic, copy) typewriter::SessionStatsSnapshot (^onGetStats)(void);
@property(nonatomic, copy) void (^onResetStats)(void);

// Tab 1 controls
@property(nonatomic, strong) NSPopUpButton* packPopup;
@property(nonatomic, strong) NSSlider* volumeSlider;
@property(nonatomic, strong) NSTextField* volumeValLabel;
@property(nonatomic, strong) NSSlider* pitchSlider;
@property(nonatomic, strong) NSTextField* pitchLabel;
@property(nonatomic, strong) NSSlider* toneSlider;
@property(nonatomic, strong) NSTextField* toneLabel;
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
@property(nonatomic, strong) NSButton* lowCutCheck;
@property(nonatomic, strong) NSButton* mediaBoostCheck;
@property(nonatomic, strong) NSSlider* mediaBoostSlider;
@property(nonatomic, strong) NSTextField* mediaBoostLabel;
@property(nonatomic, strong) NSButton* deviceProfilesCheck;
@property(nonatomic, strong) NSButton* normalizeCheck;
@property(nonatomic, strong) NSPopUpButton* bellPopup;
@property(nonatomic, strong) NSTextField* marginColField;
@property(nonatomic, strong) NSPopUpButton* idlePopup;

// Tab 2 controls
@property(nonatomic, strong) NSButton* muteSpeakerCheck;
@property(nonatomic, strong) NSButton* muteMicCheck;
@property(nonatomic, strong) NSPopUpButton* runningAppsPopup;
@property(nonatomic, strong) NSTextField* bundleIdField;
@property(nonatomic, strong) NSPopUpButton* ruleActionPopup;
@property(nonatomic, strong) NSTableView* rulesTable;
@property(nonatomic, strong) NSMutableArray<NSDictionary<NSString*, NSString*>*>* ruleRows;

@property(nonatomic, strong) NSButton* hotkeyCheck;
@property(nonatomic, strong) NSTextField* toggleHotkeyField;
@property(nonatomic, strong) NSButton* toggleRecordBtn;
@property(nonatomic, strong) NSTextField* nextPackHotkeyField;
@property(nonatomic, strong) NSButton* nextPackRecordBtn;
@property(nonatomic, strong) id keyEventMonitor;
@property(nonatomic, assign) int recordingTarget; // 0=none, 1=toggle, 2=next_pack

// Tab 3 controls
@property(nonatomic, strong) NSTextField* statsTotalVal;
@property(nonatomic, strong) NSTextField* statsWpmVal;
@property(nonatomic, strong) NSTextField* statsPeakVal;
@property(nonatomic, strong) NSTextField* statsPacksVal;
@property(nonatomic, strong) NSButton* showStatsMenuCheck;
@end

@implementation TypewriterPreferencesController

- (void)stopHotkeyRecording {
    if (self.keyEventMonitor) {
        [NSEvent removeMonitor:self.keyEventMonitor];
        self.keyEventMonitor = nil;
    }
    self.recordingTarget = 0;
    self.toggleRecordBtn.title = typewriter::macos::l10n("prefs.record");
    self.nextPackRecordBtn.title = typewriter::macos::l10n("prefs.record");
    self.toggleHotkeyField.stringValue = display_for_hotkey_string(self.currentCfg.toggle_hotkey);
    self.nextPackHotkeyField.stringValue =
        display_for_hotkey_string(self.currentCfg.next_pack_hotkey);
}

- (void)windowWillClose:(NSNotification*)notification {
    (void)notification;
    [self stopHotkeyRecording];
}

- (void)rebuildRuleRows {
    NSMutableArray* rows = [NSMutableArray array];
    for (const auto& [bundle, action] : self.currentCfg.app_rules) {
        [rows addObject:@{
            @"bundle": [NSString stringWithUTF8String:bundle.c_str()],
            @"action": [NSString stringWithUTF8String:action.c_str()]
        }];
    }
    self.ruleRows = rows;
    [self.rulesTable reloadData];
}

- (void)refreshStatsDisplay {
    if (!self.onGetStats) {
        return;
    }
    const auto stats = self.onGetStats();
    self.statsTotalVal.stringValue =
        [NSString stringWithFormat:@"%llu", static_cast<unsigned long long>(stats.total_keystrokes)];
    self.statsWpmVal.stringValue = [NSString stringWithFormat:@"%.1f WPM", stats.current_wpm];
    self.statsPeakVal.stringValue = [NSString stringWithFormat:@"%.1f WPM", stats.peak_wpm];

    NSMutableString* packSummary = [NSMutableString string];
    for (const auto& [p, cnt] : stats.pack_counts) {
        if (packSummary.length > 0) {
            [packSummary appendString:@"   "];
        }
        [packSummary appendFormat:@"%s: %llu", p.c_str(), static_cast<unsigned long long>(cnt)];
    }
    self.statsPacksVal.stringValue = (packSummary.length > 0) ? packSummary : @"-";
}

- (void)tabView:(NSTabView*)tabView didSelectTabViewItem:(NSTabViewItem*)tabViewItem {
    (void)tabView;
    (void)tabViewItem;
    [self refreshStatsDisplay];
}

- (NSInteger)numberOfRowsInTableView:(NSTableView*)tableView {
    (void)tableView;
    return static_cast<NSInteger>(self.ruleRows.count);
}

- (id)tableView:(NSTableView*)tableView
    objectValueForTableColumn:(NSTableColumn*)tableColumn
            row:(NSInteger)row {
    (void)tableView;
    if (row < 0 || static_cast<NSUInteger>(row) >= self.ruleRows.count) {
        return @"";
    }
    NSDictionary<NSString*, NSString*>* dict = self.ruleRows[static_cast<NSUInteger>(row)];
    NSString* cell = dict[tableColumn.identifier];
    return cell ? cell : @"";
}

- (void)syncFromUI:(bool)saveToDisk {
    typewriter::Config cfg = self.currentCfg;
    if (self.packPopup.selectedItem.representedObject) {
        NSString* p = self.packPopup.selectedItem.representedObject;
        cfg.pack_name = std::string(p.UTF8String);
    }
    cfg.volume = static_cast<float>(self.volumeSlider.doubleValue / 100.0);
    cfg.pitch_semitones =
        static_cast<float>(std::lround(self.pitchSlider.doubleValue * 2.0)) * 0.5f;
    cfg.tone_tilt = static_cast<float>(self.toneSlider.doubleValue / 100.0);
    cfg.key_up_enabled = (self.keyUpCheck.state == NSControlStateValueOn);
    cfg.key_up_gain = static_cast<float>(self.keyUpGainSlider.doubleValue / 100.0);
    cfg.auto_repeat_enabled = (self.repeatCheck.state == NSControlStateValueOn);
    cfg.max_repeat_hz = static_cast<float>(self.repeatHzSlider.integerValue);
    cfg.stereo_pan_strength = static_cast<float>(self.panSlider.doubleValue / 100.0);
    cfg.velocity_dynamics = static_cast<float>(self.velocitySlider.doubleValue / 100.0);
    cfg.room_resonance = static_cast<float>(self.resonanceSlider.doubleValue / 100.0);
    cfg.low_cut_enabled = (self.lowCutCheck.state == NSControlStateValueOn);
    cfg.media_boost_enabled = (self.mediaBoostCheck.state == NSControlStateValueOn);
    cfg.media_boost_db = static_cast<float>(std::lround(self.mediaBoostSlider.doubleValue));
    cfg.remember_device_profiles = (self.deviceProfilesCheck.state == NSControlStateValueOn);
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
    cfg.show_session_stats = (self.showStatsMenuCheck.state == NSControlStateValueOn);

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
    const double st = std::lround(self.pitchSlider.doubleValue * 2.0) * 0.5;
    self.pitchLabel.stringValue =
        (std::abs(st) < 0.05) ? @"+0.0 st" : [NSString stringWithFormat:@"%+.1f st", st];
    const int tonePct = static_cast<int>(std::lround(self.toneSlider.doubleValue));
    if (std::abs(tonePct) <= 2) {
        self.toneLabel.stringValue = @"Neutral";
    } else if (tonePct < 0) {
        self.toneLabel.stringValue = [NSString stringWithFormat:@"Warm %d%%", tonePct];
    } else {
        self.toneLabel.stringValue = [NSString stringWithFormat:@"Bright +%d%%", tonePct];
    }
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
    self.mediaBoostLabel.stringValue =
        [NSString stringWithFormat:@"+%d dB", static_cast<int>(std::lround(self.mediaBoostSlider.doubleValue))];
}

- (void)handleControlChanged:(id)sender {
    (void)sender;
    [self syncFromUI:false];
}

- (void)handleRunningAppPicked:(id)sender {
    (void)sender;
    NSString* bid = self.runningAppsPopup.selectedItem.representedObject;
    if ([bid isKindOfClass:[NSString class]] && bid.length > 0) {
        self.bundleIdField.stringValue = bid;
    }
}

- (void)handleAddRule:(id)sender {
    (void)sender;
    NSString* rawBid = [self.bundleIdField.stringValue
        stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
    NSString* act = self.ruleActionPopup.selectedItem.representedObject;
    if (rawBid.length == 0 || ![act isKindOfClass:[NSString class]] || act.length == 0) {
        return;
    }
    typewriter::Config cfg = self.currentCfg;
    cfg.app_rules[std::string(rawBid.UTF8String)] = std::string(act.UTF8String);
    self.currentCfg = cfg;
    [self rebuildRuleRows];
    [self syncFromUI:false];
}

- (void)handleRemoveRule:(id)sender {
    (void)sender;
    const NSInteger sel = self.rulesTable.selectedRow;
    if (sel < 0 || static_cast<NSUInteger>(sel) >= self.ruleRows.count) {
        return;
    }
    NSString* bid = self.ruleRows[static_cast<NSUInteger>(sel)][@"bundle"];
    if (!bid) {
        return;
    }
    typewriter::Config cfg = self.currentCfg;
    cfg.app_rules.erase(std::string(bid.UTF8String));
    self.currentCfg = cfg;
    [self rebuildRuleRows];
    [self syncFromUI:false];
}

- (void)startRecordingTarget:(int)target {
    if (self.recordingTarget == target) {
        [self stopHotkeyRecording];
        return;
    }
    [self stopHotkeyRecording];
    self.recordingTarget = target;
    if (target == 1) {
        self.toggleRecordBtn.title = @"...";
        self.toggleHotkeyField.stringValue = typewriter::macos::l10n("prefs.press_keys");
    } else {
        self.nextPackRecordBtn.title = @"...";
        self.nextPackHotkeyField.stringValue = typewriter::macos::l10n("prefs.press_keys");
    }

    __weak TypewriterPreferencesController* weakSelf = self;
    self.keyEventMonitor = [NSEvent
        addLocalMonitorForEventsMatchingMask:NSEventMaskKeyDown
                                     handler:^NSEvent*(NSEvent* ev) {
        TypewriterPreferencesController* strongSelf = weakSelf;
        if (!strongSelf || strongSelf.recordingTarget == 0) {
            return ev;
        }
        const NSEventModifierFlags mods =
            ev.modifierFlags & NSEventModifierFlagDeviceIndependentFlagsMask;
        const bool ctrl = (mods & NSEventModifierFlagControl) != 0;
        const bool opt = (mods & NSEventModifierFlagOption) != 0;
        const bool cmd = (mods & NSEventModifierFlagCommand) != 0;
        const bool shift = (mods & NSEventModifierFlagShift) != 0;

        if (ev.keyCode == kVK_Escape && !ctrl && !opt && !cmd) {
            [strongSelf stopHotkeyRecording];
            return nil;
        }

        const std::string key_tok = typewriter::macos::hotkey_key_from_vk(ev.keyCode);
        typewriter::HotkeySpec spec{ctrl, opt, cmd, shift, key_tok};
        if (!spec.valid()) {
            NSBeep();
            return nil;
        }

        typewriter::Config next = strongSelf.currentCfg;
        const std::string formatted = typewriter::format_hotkey(spec);
        if (strongSelf.recordingTarget == 1) {
            next.toggle_hotkey = formatted;
            next.toggle_hotkey_enabled = true;
            strongSelf.hotkeyCheck.state = NSControlStateValueOn;
        } else {
            next.next_pack_hotkey = formatted;
        }
        strongSelf.currentCfg = next;
        [strongSelf stopHotkeyRecording];
        [strongSelf syncFromUI:false];
        return nil;
    }];
}

- (void)handleRecordToggleHotkey:(id)sender {
    (void)sender;
    [self startRecordingTarget:1];
}

- (void)handleClearToggleHotkey:(id)sender {
    (void)sender;
    [self stopHotkeyRecording];
    typewriter::Config next = self.currentCfg;
    next.toggle_hotkey_enabled = false;
    self.hotkeyCheck.state = NSControlStateValueOff;
    self.currentCfg = next;
    [self syncFromUI:false];
}

- (void)handleRecordNextPackHotkey:(id)sender {
    (void)sender;
    [self startRecordingTarget:2];
}

- (void)handleClearNextPackHotkey:(id)sender {
    (void)sender;
    [self stopHotkeyRecording];
    typewriter::Config next = self.currentCfg;
    next.next_pack_hotkey.clear();
    self.currentCfg = next;
    self.nextPackHotkeyField.stringValue = @"None";
    [self syncFromUI:false];
}

- (void)handleResetStats:(id)sender {
    (void)sender;
    if (self.onResetStats) {
        self.onResetStats();
    }
    [self refreshStatsDisplay];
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

- (void)handlePreviewPack:(id)sender {
    (void)sender;
    [self syncFromUI:false];
    if (self.onPreviewPack) {
        self.onPreviewPack();
    }
}

- (void)handleImportPack:(id)sender {
    (void)sender;
    NSOpenPanel* panel = [NSOpenPanel openPanel];
    panel.canChooseDirectories = YES;
    panel.canChooseFiles = NO;
    panel.allowsMultipleSelection = NO;
    panel.title = typewriter::macos::l10n("prefs.import_title");
    panel.prompt = typewriter::macos::l10n("prefs.import_ok");
    panel.message = typewriter::macos::l10n("prefs.import_prompt");
    if ([panel runModal] != NSModalResponseOK || !panel.URL) {
        return;
    }

    const std::string src_dir(panel.URL.path.UTF8String);
    std::string out_pack;
    std::string err;
    if (!self.onImportPack || !self.onImportPack(src_dir, out_pack, err)) {
        NSAlert* alert = [[NSAlert alloc] init];
        alert.alertStyle = NSAlertStyleWarning;
        alert.messageText = typewriter::macos::l10n("prefs.import_failed");
        alert.informativeText = [NSString stringWithUTF8String:err.c_str()];
        [alert runModal];
        return;
    }

    NSString* packNs = [NSString stringWithUTF8String:out_pack.c_str()];
    NSInteger foundIdx = -1;
    for (NSInteger i = 0; i < self.packPopup.numberOfItems; ++i) {
        NSString* rep = [self.packPopup itemAtIndex:i].representedObject;
        if ([rep isEqualToString:packNs]) {
            foundIdx = i;
            break;
        }
    }
    if (foundIdx < 0) {
        [self.packPopup addItemWithTitle:packNs];
        self.packPopup.lastItem.representedObject = packNs;
        foundIdx = self.packPopup.numberOfItems - 1;
        [self.ruleActionPopup addItemWithTitle:packNs];
        self.ruleActionPopup.lastItem.representedObject = packNs;
    }
    [self.packPopup selectItemAtIndex:foundIdx];
    [self syncFromUI:true];

    NSAlert* okAlert = [[NSAlert alloc] init];
    okAlert.messageText = typewriter::macos::l10n("prefs.import_ok");
    okAlert.informativeText = packNs;
    [okAlert runModal];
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
        if (impl->controller) {
            [impl->controller stopHotkeyRecording];
        }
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
        impl->controller.onPreviewPack = ^{
            if (callbacks.preview_pack) {
                callbacks.preview_pack();
            }
        };
        impl->controller.onImportPack =
            ^bool(const std::string& src_dir, std::string& out_pack, std::string& err) {
                if (!callbacks.import_pack_dir) {
                    err = "pack import callback unavailable";
                    return false;
                }
                return callbacks.import_pack_dir(
                    std::filesystem::path(src_dir), out_pack, err);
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
        impl->controller.onGetStats = ^SessionStatsSnapshot {
            return callbacks.get_stats ? callbacks.get_stats() : SessionStatsSnapshot{};
        };
        impl->controller.onResetStats = ^{
            if (callbacks.reset_stats) {
                callbacks.reset_stats();
            }
        };

        const CGFloat winW = 640.0;
        const CGFloat winH = 688.0;
        NSWindow* win = [[NSWindow alloc]
            initWithContentRect:NSMakeRect(0, 0, winW, winH)
                      styleMask:(NSWindowStyleMaskTitled | NSWindowStyleMaskClosable)
                        backing:NSBackingStoreBuffered
                          defer:NO];
        win.title = l10n("prefs.title");
        win.releasedWhenClosed = NO;
        win.delegate = impl->controller;

        NSView* root = win.contentView;
        TypewriterPreferencesController* ctrl = impl->controller;

        NSTabView* tabs = [[NSTabView alloc] initWithFrame:NSMakeRect(16, 56, winW - 32, winH - 72)];
        tabs.delegate = ctrl;
        [root addSubview:tabs];

        auto make_label = ^(NSView* parent, NSString* text, NSRect frame, NSTextAlignment align) {
            NSTextField* tf = [NSTextField labelWithString:text];
            tf.frame = frame;
            tf.alignment = align;
            tf.font = [NSFont systemFontOfSize:12.5];
            [parent addSubview:tf];
            return tf;
        };

        auto add_slider = ^(NSView* parent, NSString* title, CGFloat y, double minV, double maxV, double curV,
                            NSSlider** outSlider, NSTextField** outVal) {
            make_label(parent, title, NSMakeRect(14, y + 2, 195, 20), NSTextAlignmentRight);
            NSSlider* s = [NSSlider sliderWithValue:curV
                                           minValue:minV
                                           maxValue:maxV
                                             target:ctrl
                                             action:@selector(handleControlChanged:)];
            s.frame = NSMakeRect(216, y, 246, 22);
            s.continuous = YES;
            [parent addSubview:s];
            NSTextField* val = make_label(parent, @"", NSMakeRect(468, y + 2, 116, 20), NSTextAlignmentLeft);
            *outSlider = s;
            *outVal = val;
        };

        std::vector<std::string> packs = {"buckling"};
        for (const auto& desc : typewriter::builtin_dsp_packs()) {
            packs.emplace_back(desc.id);
        }
        for (const auto& p : snapshot.available_packs) {
            if (std::find(packs.begin(), packs.end(), p) == packs.end()) {
                packs.push_back(p);
            }
        }

        // TAB 1: Audio & Device
        NSTabViewItem* tab1 = [[NSTabViewItem alloc] initWithIdentifier:@"audio"];
        tab1.label = l10n("tab.audio");
        NSView* v1 = [[NSView alloc] initWithFrame:tabs.contentRect];
        tab1.view = v1;

        CGFloat y = tabs.contentRect.size.height - 36.0;
        make_label(v1, l10n("prefs.pack"), NSMakeRect(14, y + 3, 195, 20), NSTextAlignmentRight);
        NSPopUpButton* packPop = [[NSPopUpButton alloc] initWithFrame:NSMakeRect(216, y, 250, 26)
                                                            pullsDown:NO];
        NSInteger selectedIdx = 0;
        for (size_t i = 0; i < packs.size(); ++i) {
            const std::string& p = packs[i];
            [packPop addItemWithTitle:display_title_for_pack(p)];
            packPop.lastItem.representedObject = [NSString stringWithUTF8String:p.c_str()];
            if (p == snapshot.cfg.pack_name) {
                selectedIdx = static_cast<NSInteger>(i);
            }
        }
        [packPop selectItemAtIndex:selectedIdx];
        packPop.target = ctrl;
        packPop.action = @selector(handleControlChanged:);
        [v1 addSubview:packPop];
        ctrl.packPopup = packPop;

        NSButton* previewBtn = [NSButton buttonWithTitle:l10n("prefs.preview")
                                                  target:ctrl
                                                  action:@selector(handlePreviewPack:)];
        previewBtn.frame = NSMakeRect(472, y - 1, 96, 28);
        [v1 addSubview:previewBtn];

        y -= 32.0;
        NSSlider* sPtr = nil;
        NSTextField* lPtr = nil;
        add_slider(v1, l10n("prefs.volume"), y, 0.0, 100.0, snapshot.cfg.volume * 100.0, &sPtr, &lPtr);
        ctrl.volumeSlider = sPtr;
        ctrl.volumeValLabel = lPtr;

        y -= 28.0;
        add_slider(v1, l10n("prefs.pitch"), y, -6.0, 6.0, snapshot.cfg.pitch_semitones, &sPtr, &lPtr);
        ctrl.pitchSlider = sPtr;
        ctrl.pitchLabel = lPtr;

        y -= 28.0;
        add_slider(v1, l10n("prefs.tone"), y, -100.0, 100.0, snapshot.cfg.tone_tilt * 100.0, &sPtr, &lPtr);
        ctrl.toneSlider = sPtr;
        ctrl.toneLabel = lPtr;

        y -= 28.0;
        NSButton* keyUpChk = [NSButton checkboxWithTitle:l10n("prefs.keyup")
                                                  target:ctrl
                                                  action:@selector(handleControlChanged:)];
        keyUpChk.frame = NSMakeRect(216, y, 290, 22);
        keyUpChk.state = snapshot.cfg.key_up_enabled ? NSControlStateValueOn : NSControlStateValueOff;
        [v1 addSubview:keyUpChk];
        ctrl.keyUpCheck = keyUpChk;

        y -= 28.0;
        add_slider(v1, l10n("prefs.keyup_gain"), y, 0.0, 150.0, snapshot.cfg.key_up_gain * 100.0, &sPtr, &lPtr);
        ctrl.keyUpGainSlider = sPtr;
        ctrl.keyUpGainLabel = lPtr;

        y -= 28.0;
        NSButton* repChk = [NSButton checkboxWithTitle:l10n("prefs.repeat")
                                                target:ctrl
                                                action:@selector(handleControlChanged:)];
        repChk.frame = NSMakeRect(216, y, 290, 22);
        repChk.state = snapshot.cfg.auto_repeat_enabled ? NSControlStateValueOn : NSControlStateValueOff;
        [v1 addSubview:repChk];
        ctrl.repeatCheck = repChk;

        y -= 28.0;
        add_slider(v1, l10n("prefs.repeat_hz"), y, 5.0, 100.0, snapshot.cfg.max_repeat_hz, &sPtr, &lPtr);
        ctrl.repeatHzSlider = sPtr;
        ctrl.repeatHzLabel = lPtr;

        y -= 28.0;
        add_slider(v1, l10n("prefs.pan"), y, 0.0, 100.0, snapshot.cfg.stereo_pan_strength * 100.0, &sPtr, &lPtr);
        ctrl.panSlider = sPtr;
        ctrl.panLabel = lPtr;

        y -= 28.0;
        add_slider(v1, l10n("prefs.velocity"), y, 0.0, 100.0, snapshot.cfg.velocity_dynamics * 100.0, &sPtr, &lPtr);
        ctrl.velocitySlider = sPtr;
        ctrl.velocityLabel = lPtr;

        y -= 28.0;
        add_slider(v1, l10n("prefs.resonance"), y, 0.0, 100.0, snapshot.cfg.room_resonance * 100.0, &sPtr, &lPtr);
        ctrl.resonanceSlider = sPtr;
        ctrl.resonanceLabel = lPtr;

        y -= 26.0;
        NSButton* lowCutChk = [NSButton checkboxWithTitle:l10n("prefs.low_cut")
                                                   target:ctrl
                                                   action:@selector(handleControlChanged:)];
        lowCutChk.frame = NSMakeRect(216, y, 310, 22);
        lowCutChk.state = snapshot.cfg.low_cut_enabled ? NSControlStateValueOn : NSControlStateValueOff;
        [v1 addSubview:lowCutChk];
        ctrl.lowCutCheck = lowCutChk;

        y -= 24.0;
        NSButton* mediaBoostChk = [NSButton checkboxWithTitle:l10n("prefs.media_boost")
                                                       target:ctrl
                                                       action:@selector(handleControlChanged:)];
        mediaBoostChk.frame = NSMakeRect(216, y, 330, 22);
        mediaBoostChk.state =
            snapshot.cfg.media_boost_enabled ? NSControlStateValueOn : NSControlStateValueOff;
        [v1 addSubview:mediaBoostChk];
        ctrl.mediaBoostCheck = mediaBoostChk;

        y -= 28.0;
        add_slider(v1,
                   l10n("prefs.media_boost_db"),
                   y,
                   0.0,
                   24.0,
                   snapshot.cfg.media_boost_db,
                   &sPtr,
                   &lPtr);
        ctrl.mediaBoostSlider = sPtr;
        ctrl.mediaBoostLabel = lPtr;

        y -= 24.0;
        NSButton* profChk = [NSButton checkboxWithTitle:l10n("prefs.device_profiles")
                                                 target:ctrl
                                                 action:@selector(handleControlChanged:)];
        profChk.frame = NSMakeRect(216, y, 365, 22);
        profChk.state = snapshot.cfg.remember_device_profiles ? NSControlStateValueOn : NSControlStateValueOff;
        [v1 addSubview:profChk];
        ctrl.deviceProfilesCheck = profChk;

        y -= 22.0;
        make_label(v1, l10n("prefs.active_device"), NSMakeRect(14, y, 195, 18), NSTextAlignmentRight);
        NSString* devText = snapshot.current_device_name.empty()
            ? @"-"
            : [NSString stringWithUTF8String:snapshot.current_device_name.c_str()];
        NSTextField* devVal = make_label(v1, devText, NSMakeRect(216, y, 300, 18), NSTextAlignmentLeft);
        devVal.textColor = [NSColor secondaryLabelColor];

        y -= 24.0;
        NSButton* normChk = [NSButton checkboxWithTitle:l10n("prefs.normalize")
                                                 target:ctrl
                                                 action:@selector(handleControlChanged:)];
        normChk.frame = NSMakeRect(216, y, 310, 22);
        normChk.state = snapshot.cfg.normalize_packs ? NSControlStateValueOn : NSControlStateValueOff;
        [v1 addSubview:normChk];
        ctrl.normalizeCheck = normChk;

        y -= 32.0;
        make_label(v1, l10n("prefs.bell"), NSMakeRect(14, y + 3, 195, 20), NSTextAlignmentRight);
        NSPopUpButton* bellPop = [[NSPopUpButton alloc] initWithFrame:NSMakeRect(216, y, 136, 26)
                                                            pullsDown:NO];
        [bellPop addItemsWithTitles:@[@"Off", @"On Return", @"At Column"]];
        if (snapshot.cfg.margin_bell_mode == MarginBellMode::OnReturn) [bellPop selectItemAtIndex:1];
        else if (snapshot.cfg.margin_bell_mode == MarginBellMode::AtColumn) [bellPop selectItemAtIndex:2];
        else [bellPop selectItemAtIndex:0];
        bellPop.target = ctrl;
        bellPop.action = @selector(handleControlChanged:);
        [v1 addSubview:bellPop];
        ctrl.bellPopup = bellPop;

        make_label(v1, l10n("prefs.margin_col"), NSMakeRect(356, y + 3, 62, 20), NSTextAlignmentRight);
        NSTextField* colTf = [NSTextField textFieldWithString:
            [NSString stringWithFormat:@"%u", snapshot.cfg.margin_bell_column]];
        colTf.frame = NSMakeRect(424, y + 2, 58, 22);
        [v1 addSubview:colTf];
        ctrl.marginColField = colTf;

        y -= 32.0;
        make_label(v1, l10n("prefs.idle"), NSMakeRect(14, y + 3, 195, 20), NSTextAlignmentRight);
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
        [v1 addSubview:idlePop];
        ctrl.idlePopup = idlePop;

        [tabs addTabViewItem:tab1];

        // TAB 2: Smart Rules & Hotkeys
        NSTabViewItem* tab2 = [[NSTabViewItem alloc] initWithIdentifier:@"rules"];
        tab2.label = l10n("tab.rules");
        NSView* v2 = [[NSView alloc] initWithFrame:tabs.contentRect];
        tab2.view = v2;

        CGFloat y2 = tabs.contentRect.size.height - 34.0;
        NSButton* spkChk = [NSButton checkboxWithTitle:l10n("menu.auto_mute_speaker")
                                                target:ctrl
                                                action:@selector(handleControlChanged:)];
        spkChk.frame = NSMakeRect(22, y2, 480, 22);
        spkChk.state = snapshot.cfg.mute_on_builtin_speaker ? NSControlStateValueOn : NSControlStateValueOff;
        [v2 addSubview:spkChk];
        ctrl.muteSpeakerCheck = spkChk;

        y2 -= 26.0;
        NSButton* micChk = [NSButton checkboxWithTitle:l10n("menu.auto_mute_mic")
                                                target:ctrl
                                                action:@selector(handleControlChanged:)];
        micChk.frame = NSMakeRect(22, y2, 480, 22);
        micChk.state = snapshot.cfg.mute_on_mic_active ? NSControlStateValueOn : NSControlStateValueOff;
        [v2 addSubview:micChk];
        ctrl.muteMicCheck = micChk;

        y2 -= 30.0;
        NSTextField* rulesHdr = make_label(v2, l10n("prefs.app_rules"),
                                           NSMakeRect(22, y2, 480, 20), NSTextAlignmentLeft);
        rulesHdr.font = [NSFont systemFontOfSize:12.5 weight:NSFontWeightSemibold];

        y2 -= 30.0;
        NSPopUpButton* appPick = [[NSPopUpButton alloc] initWithFrame:NSMakeRect(22, y2, 220, 24)
                                                            pullsDown:NO];
        [appPick addItemWithTitle:l10n("prefs.running_apps")];
        appPick.lastItem.representedObject = @"";
        for (const auto& [appName, bundleId] : snapshot.running_apps) {
            NSString* itemTitle = [NSString stringWithFormat:@"%s (%s)",
                                   appName.c_str(), bundleId.c_str()];
            [appPick addItemWithTitle:itemTitle];
            appPick.lastItem.representedObject = [NSString stringWithUTF8String:bundleId.c_str()];
        }
        appPick.target = ctrl;
        appPick.action = @selector(handleRunningAppPicked:);
        [v2 addSubview:appPick];
        ctrl.runningAppsPopup = appPick;

        NSPopUpButton* actionPop = [[NSPopUpButton alloc] initWithFrame:NSMakeRect(250, y2, 168, 24)
                                                              pullsDown:NO];
        [actionPop addItemWithTitle:l10n("prefs.rule_mute")];
        actionPop.lastItem.representedObject = @"mute";
        for (const auto& p : packs) {
            [actionPop addItemWithTitle:[NSString stringWithUTF8String:p.c_str()]];
            actionPop.lastItem.representedObject = [NSString stringWithUTF8String:p.c_str()];
        }
        [v2 addSubview:actionPop];
        ctrl.ruleActionPopup = actionPop;

        NSButton* addRuleBtn = [NSButton buttonWithTitle:l10n("prefs.add_rule")
                                                  target:ctrl
                                                  action:@selector(handleAddRule:)];
        addRuleBtn.frame = NSMakeRect(424, y2 - 2, 108, 28);
        [v2 addSubview:addRuleBtn];

        y2 -= 28.0;
        make_label(v2, l10n("prefs.bundle_id"), NSMakeRect(22, y2 + 2, 140, 18), NSTextAlignmentLeft);
        NSTextField* bidTf = [NSTextField textFieldWithString:@""];
        bidTf.placeholderString = @"com.apple.Terminal or us.zoom.*";
        bidTf.frame = NSMakeRect(166, y2, 252, 22);
        [v2 addSubview:bidTf];
        ctrl.bundleIdField = bidTf;

        NSButton* rmRuleBtn = [NSButton buttonWithTitle:l10n("prefs.remove_rule")
                                                 target:ctrl
                                                 action:@selector(handleRemoveRule:)];
        rmRuleBtn.frame = NSMakeRect(424, y2 - 3, 108, 28);
        [v2 addSubview:rmRuleBtn];

        y2 -= 146.0;
        NSScrollView* scroll = [[NSScrollView alloc] initWithFrame:NSMakeRect(22, y2, 510, 138)];
        scroll.hasVerticalScroller = YES;
        scroll.borderType = NSBezelBorder;
        NSTableView* tv = [[NSTableView alloc] initWithFrame:scroll.bounds];
        NSTableColumn* colB = [[NSTableColumn alloc] initWithIdentifier:@"bundle"];
        colB.title = @"Bundle ID / Pattern";
        colB.width = 330;
        [tv addTableColumn:colB];
        NSTableColumn* colA = [[NSTableColumn alloc] initWithIdentifier:@"action"];
        colA.title = @"Action / Pack";
        colA.width = 155;
        [tv addTableColumn:colA];
        tv.dataSource = ctrl;
        tv.delegate = ctrl;
        scroll.documentView = tv;
        [v2 addSubview:scroll];
        ctrl.rulesTable = tv;
        [ctrl rebuildRuleRows];

        y2 -= 28.0;
        NSTextField* hkHdr = make_label(v2, l10n("prefs.hotkeys_title"),
                                        NSMakeRect(22, y2, 480, 20), NSTextAlignmentLeft);
        hkHdr.font = [NSFont systemFontOfSize:12.5 weight:NSFontWeightSemibold];

        y2 -= 26.0;
        NSButton* hotChk = [NSButton checkboxWithTitle:l10n("prefs.hotkey")
                                                target:ctrl
                                                action:@selector(handleControlChanged:)];
        hotChk.frame = NSMakeRect(22, y2, 320, 22);
        hotChk.state = snapshot.cfg.toggle_hotkey_enabled ? NSControlStateValueOn : NSControlStateValueOff;
        [v2 addSubview:hotChk];
        ctrl.hotkeyCheck = hotChk;

        y2 -= 30.0;
        make_label(v2, l10n("prefs.toggle_hotkey"), NSMakeRect(22, y2 + 2, 165, 20), NSTextAlignmentRight);
        NSTextField* thkTf = [NSTextField textFieldWithString:
            display_for_hotkey_string(snapshot.cfg.toggle_hotkey)];
        thkTf.editable = NO;
        thkTf.frame = NSMakeRect(194, y2, 160, 22);
        [v2 addSubview:thkTf];
        ctrl.toggleHotkeyField = thkTf;

        NSButton* tRecBtn = [NSButton buttonWithTitle:l10n("prefs.record")
                                               target:ctrl
                                               action:@selector(handleRecordToggleHotkey:)];
        tRecBtn.frame = NSMakeRect(360, y2 - 3, 102, 28);
        [v2 addSubview:tRecBtn];
        ctrl.toggleRecordBtn = tRecBtn;

        NSButton* tClrBtn = [NSButton buttonWithTitle:l10n("prefs.clear")
                                               target:ctrl
                                               action:@selector(handleClearToggleHotkey:)];
        tClrBtn.frame = NSMakeRect(466, y2 - 3, 66, 28);
        [v2 addSubview:tClrBtn];

        y2 -= 32.0;
        make_label(v2, l10n("prefs.next_pack_hotkey"), NSMakeRect(22, y2 + 2, 165, 20), NSTextAlignmentRight);
        NSTextField* nhkTf = [NSTextField textFieldWithString:
            display_for_hotkey_string(snapshot.cfg.next_pack_hotkey)];
        nhkTf.editable = NO;
        nhkTf.frame = NSMakeRect(194, y2, 160, 22);
        [v2 addSubview:nhkTf];
        ctrl.nextPackHotkeyField = nhkTf;

        NSButton* nRecBtn = [NSButton buttonWithTitle:l10n("prefs.record")
                                               target:ctrl
                                               action:@selector(handleRecordNextPackHotkey:)];
        nRecBtn.frame = NSMakeRect(360, y2 - 3, 102, 28);
        [v2 addSubview:nRecBtn];
        ctrl.nextPackRecordBtn = nRecBtn;

        NSButton* nClrBtn = [NSButton buttonWithTitle:l10n("prefs.clear")
                                               target:ctrl
                                               action:@selector(handleClearNextPackHotkey:)];
        nClrBtn.frame = NSMakeRect(466, y2 - 3, 66, 28);
        [v2 addSubview:nClrBtn];

        [tabs addTabViewItem:tab2];

        // TAB 3: Session & Updates
        NSTabViewItem* tab3 = [[NSTabViewItem alloc] initWithIdentifier:@"session"];
        tab3.label = l10n("tab.session");
        NSView* v3 = [[NSView alloc] initWithFrame:tabs.contentRect];
        tab3.view = v3;

        CGFloat y3 = tabs.contentRect.size.height - 42.0;
        NSTextField* stHdr = make_label(v3, l10n("prefs.stats_title"),
                                        NSMakeRect(22, y3, 490, 22), NSTextAlignmentLeft);
        stHdr.font = [NSFont systemFontOfSize:13.0 weight:NSFontWeightSemibold];

        y3 -= 34.0;
        make_label(v3, l10n("prefs.stats_total"), NSMakeRect(22, y3, 195, 20), NSTextAlignmentRight);
        ctrl.statsTotalVal = make_label(v3, @"0", NSMakeRect(225, y3, 280, 20), NSTextAlignmentLeft);

        y3 -= 28.0;
        make_label(v3, l10n("prefs.stats_wpm"), NSMakeRect(22, y3, 195, 20), NSTextAlignmentRight);
        ctrl.statsWpmVal = make_label(v3, @"0.0 WPM", NSMakeRect(225, y3, 280, 20), NSTextAlignmentLeft);

        y3 -= 28.0;
        make_label(v3, l10n("prefs.stats_peak"), NSMakeRect(22, y3, 195, 20), NSTextAlignmentRight);
        ctrl.statsPeakVal = make_label(v3, @"0.0 WPM", NSMakeRect(225, y3, 280, 20), NSTextAlignmentLeft);

        y3 -= 32.0;
        make_label(v3, l10n("prefs.stats_packs"), NSMakeRect(22, y3, 195, 20), NSTextAlignmentRight);
        ctrl.statsPacksVal = make_label(v3, @"-", NSMakeRect(225, y3 - 18, 290, 38), NSTextAlignmentLeft);

        y3 -= 48.0;
        NSButton* showStChk = [NSButton checkboxWithTitle:l10n("prefs.show_stats_menu")
                                                   target:ctrl
                                                   action:@selector(handleControlChanged:)];
        showStChk.frame = NSMakeRect(225, y3, 300, 22);
        showStChk.state = snapshot.cfg.show_session_stats ? NSControlStateValueOn : NSControlStateValueOff;
        [v3 addSubview:showStChk];
        ctrl.showStatsMenuCheck = showStChk;

        y3 -= 38.0;
        NSButton* resetStBtn = [NSButton buttonWithTitle:l10n("prefs.reset_stats")
                                                  target:ctrl
                                                  action:@selector(handleResetStats:)];
        resetStBtn.frame = NSMakeRect(225, y3, 180, 28);
        [v3 addSubview:resetStBtn];

        [tabs addTabViewItem:tab3];
        [ctrl refreshStatsDisplay];

        // Bottom shared action bar
        NSButton* packsBtn = [NSButton buttonWithTitle:l10n("prefs.open_packs")
                                                target:ctrl
                                                action:@selector(handleOpenPacks:)];
        packsBtn.frame = NSMakeRect(16, 14, 120, 30);
        [root addSubview:packsBtn];

        NSButton* importBtn = [NSButton buttonWithTitle:l10n("prefs.import_pack")
                                                 target:ctrl
                                                 action:@selector(handleImportPack:)];
        importBtn.frame = NSMakeRect(142, 14, 112, 30);
        [root addSubview:importBtn];

        NSButton* updBtn = [NSButton buttonWithTitle:l10n("prefs.updates")
                                              target:ctrl
                                              action:@selector(handleCheckUpdates:)];
        updBtn.frame = NSMakeRect(260, 14, 130, 30);
        [root addSubview:updBtn];

        NSButton* relBtn = [NSButton buttonWithTitle:l10n("prefs.reload")
                                              target:ctrl
                                              action:@selector(handleReload:)];
        relBtn.frame = NSMakeRect(396, 14, 112, 30);
        [root addSubview:relBtn];

        NSButton* saveBtn = [NSButton buttonWithTitle:l10n("prefs.save")
                                               target:ctrl
                                               action:@selector(handleSaveAndApply:)];
        saveBtn.frame = NSMakeRect(514, 14, 110, 30);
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
        if (impl->controller) {
            [impl->controller stopHotkeyRecording];
        }
        if (impl->window) {
            impl->window.delegate = nil;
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
