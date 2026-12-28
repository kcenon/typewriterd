#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>
#import <ServiceManagement/ServiceManagement.h>

#include "platform/macos/macos_l10n.hpp"
#include "platform/macos/macos_status_bar.hpp"
#include "typewriter/audio/typewriter_synth.hpp"
#include "typewriter/core/hotkey.hpp"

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

@interface TypewriterVolumeSliderView : NSView
@property(nonatomic, strong) NSSlider* slider;
@property(nonatomic, strong) NSTextField* valueLabel;
@property(nonatomic, copy) void (^onChange)(int);
- (instancetype)initWithInitialPct:(int)pct title:(NSString*)title;
@end

@implementation TypewriterVolumeSliderView

- (instancetype)initWithInitialPct:(int)pct title:(NSString*)title {
    self = [super initWithFrame:NSMakeRect(0, 0, 260, 44)];
    if (self) {
        NSTextField* titleField = [NSTextField labelWithString:title];
        titleField.frame = NSMakeRect(18, 24, 150, 16);
        titleField.font = [NSFont systemFontOfSize:12.0 weight:NSFontWeightMedium];
        titleField.textColor = [NSColor secondaryLabelColor];
        [self addSubview:titleField];

        NSTextField* valField =
            [NSTextField labelWithString:[NSString stringWithFormat:@"%d%%", pct]];
        valField.frame = NSMakeRect(188, 24, 54, 16);
        valField.alignment = NSTextAlignmentRight;
        valField.font = [NSFont monospacedDigitSystemFontOfSize:12.0 weight:NSFontWeightMedium];
        valField.textColor = [NSColor secondaryLabelColor];
        [self addSubview:valField];
        _valueLabel = valField;

        NSSlider* slider = [NSSlider sliderWithValue:pct
                                            minValue:0.0
                                            maxValue:100.0
                                              target:self
                                              action:@selector(sliderChanged:)];
        slider.frame = NSMakeRect(18, 2, 224, 20);
        slider.continuous = YES;
        [self addSubview:slider];
        _slider = slider;
    }
    return self;
}

- (void)sliderChanged:(id)sender {
    (void)sender;
    const int pct = std::clamp(static_cast<int>(std::lround(self.slider.doubleValue)), 0, 100);
    self.valueLabel.stringValue = [NSString stringWithFormat:@"%d%%", pct];
    if (self.onChange) {
        self.onChange(pct);
    }
}

@end

@interface TypewriterStatusMenuDelegate : NSObject <NSMenuDelegate>
@property(nonatomic, assign) void* implPtr;
- (void)handleTogglePause:(id)sender;
- (void)handleSelectPack:(NSMenuItem*)sender;
- (void)handleToggleFavoritePack:(id)sender;
- (void)handleToggleMuteActiveApp:(id)sender;
- (void)handleBindPackActiveApp:(id)sender;
- (void)handleTestKey:(NSMenuItem*)sender;
- (void)handleToggleSpeakerMute:(id)sender;
- (void)handleToggleMicMute:(id)sender;
- (void)handleToggleHotkey:(id)sender;
- (void)handleToggleLowCut:(id)sender;
- (void)handleToggleMediaBoost:(id)sender;
- (void)handleToggleLoginItem:(id)sender;
- (void)handleOpenPermissions:(id)sender;
- (void)handleOpenPreferences:(id)sender;
- (void)handleReload:(id)sender;
- (void)handleCheckUpdates:(id)sender;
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

        NSBezierPath* outer = [NSBezierPath bezierPathWithRoundedRect:NSMakeRect(2.0, 2.5, 14.0, 12.5)
                                                              xRadius:2.6
                                                              yRadius:2.6];
        outer.lineWidth = 1.4;
        [outer stroke];

        NSBezierPath* inner = [NSBezierPath bezierPathWithRoundedRect:NSMakeRect(4.2, 5.2, 9.6, 7.6)
                                                              xRadius:1.6
                                                              yRadius:1.6];
        inner.lineWidth = 1.1;
        [inner stroke];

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

NSString* state_label_for_snapshot(const typewriter::macos::StatusBarSnapshot& snap) {
    using typewriter::AutoMuteReason;
    if (!snap.cg_granted) {
        return typewriter::macos::l10n("state.input_required");
    }
    if (snap.secure_input || snap.auto_mute_reason == AutoMuteReason::SecureInput) {
        return typewriter::macos::l10n("state.secure_input");
    }
    if (!snap.enabled) {
        return typewriter::macos::l10n("state.disabled");
    }
    if (snap.paused) {
        return typewriter::macos::l10n("state.paused");
    }
    switch (snap.auto_mute_reason) {
        case AutoMuteReason::BuiltinSpeaker:
            return typewriter::macos::l10n("state.builtin_speaker");
        case AutoMuteReason::MicActive:
            return typewriter::macos::l10n("state.mic_active");
        case AutoMuteReason::AppRule:
            return typewriter::macos::l10n("state.app_rule");
        case AutoMuteReason::SecureInput:
            return typewriter::macos::l10n("state.secure_input");
        case AutoMuteReason::ElevatedWindow:
            return typewriter::macos::l10n("state.elevated_window");
        case AutoMuteReason::None:
            break;
    }
    return typewriter::macos::l10n("state.active");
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

- (void)handleToggleFavoritePack:(id)sender {
    (void)sender;
    auto* impl = [self cppImpl];
    if (impl && impl->actions.toggle_favorite_current_pack) {
        impl->actions.toggle_favorite_current_pack();
    }
}

- (void)handleToggleMuteActiveApp:(id)sender {
    (void)sender;
    auto* impl = [self cppImpl];
    if (impl && impl->actions.toggle_mute_active_app) {
        impl->actions.toggle_mute_active_app();
    }
}

- (void)handleBindPackActiveApp:(id)sender {
    (void)sender;
    auto* impl = [self cppImpl];
    if (impl && impl->actions.bind_pack_active_app) {
        impl->actions.bind_pack_active_app();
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

- (void)handleToggleSpeakerMute:(id)sender {
    (void)sender;
    auto* impl = [self cppImpl];
    if (impl && impl->actions.toggle_mute_on_speaker) {
        impl->actions.toggle_mute_on_speaker();
    }
}

- (void)handleToggleMicMute:(id)sender {
    (void)sender;
    auto* impl = [self cppImpl];
    if (impl && impl->actions.toggle_mute_on_mic) {
        impl->actions.toggle_mute_on_mic();
    }
}

- (void)handleToggleHotkey:(id)sender {
    (void)sender;
    auto* impl = [self cppImpl];
    if (impl && impl->actions.toggle_hotkey) {
        impl->actions.toggle_hotkey();
    }
}

- (void)handleToggleLowCut:(id)sender {
    (void)sender;
    auto* impl = [self cppImpl];
    if (impl && impl->actions.toggle_low_cut) {
        impl->actions.toggle_low_cut();
    }
}

- (void)handleToggleMediaBoost:(id)sender {
    (void)sender;
    auto* impl = [self cppImpl];
    if (impl && impl->actions.toggle_media_boost) {
        impl->actions.toggle_media_boost();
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

- (void)handleOpenPreferences:(id)sender {
    (void)sender;
    auto* impl = [self cppImpl];
    if (impl && impl->actions.open_preferences) {
        impl->actions.open_preferences();
    }
}

- (void)handleReload:(id)sender {
    (void)sender;
    auto* impl = [self cppImpl];
    if (impl && impl->actions.reload_config) {
        impl->actions.reload_config();
    }
}

- (void)handleCheckUpdates:(id)sender {
    (void)sender;
    auto* impl = [self cppImpl];
    if (impl && impl->actions.check_updates) {
        impl->actions.check_updates();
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
    const bool muted_or_paused =
        !snap.enabled || snap.paused || snap.volume_pct == 0 ||
        snap.secure_input || snap.auto_mute_reason != AutoMuteReason::None;
    NSStatusBarButton* button = status_item.button;
    if (!button) {
        return;
    }
    button.image = create_menubar_keycap_image(muted_or_paused);
    button.appearsDisabled = muted_or_paused || !snap.cg_granted;

    NSString* state_str = state_label_for_snapshot(snap);
    const std::string& pack_label =
        snap.effective_pack.empty() ? snap.active_pack : snap.effective_pack;
    button.toolTip = [NSString stringWithFormat:@"TypewriterDaemon (%@ - %s, %d%%)",
                                                state_str,
                                                pack_label.c_str(),
                                                snap.volume_pct];
}

void MacOSStatusBar::Impl::populate_menu(NSMenu* menu) {
    [menu removeAllItems];
    const StatusBarSnapshot snap = actions.get_snapshot ? actions.get_snapshot()
                                                        : StatusBarSnapshot{};

    NSString* state_label = state_label_for_snapshot(snap);
    NSString* header_title = [NSString stringWithFormat:@"TypewriterDaemon %s - %@",
                                                        snap.version.c_str(),
                                                        state_label];
    NSMenuItem* header = [[NSMenuItem alloc] initWithTitle:header_title
                                                    action:nil
                                             keyEquivalent:@""];
    header.enabled = NO;
    [menu addItem:header];

    if (!snap.cg_granted) {
        NSMenuItem* hint = [[NSMenuItem alloc] initWithTitle:l10n("state.perm_readd_hint")
                                                      action:nil
                                               keyEquivalent:@""];
        hint.enabled = NO;
        [menu addItem:hint];
    }

    if (snap.audio_hogged) {
        NSMenuItem* hog_row = [[NSMenuItem alloc] initWithTitle:l10n("menu.audio_hogged")
                                                         action:nil
                                                  keyEquivalent:@""];
        hog_row.enabled = NO;
        [menu addItem:hog_row];
    } else if (snap.media_active && snap.media_boost_enabled && snap.media_boost_db > 0.05f) {
        NSMenuItem* media_row = [[NSMenuItem alloc] initWithTitle:l10n("menu.media_playing")
                                                           action:nil
                                                    keyEquivalent:@""];
        media_row.enabled = NO;
        [menu addItem:media_row];
    }

    if (snap.show_session_stats && snap.session_stats.total_keystrokes > 0) {
        NSMenuItem* stats_row = [[NSMenuItem alloc]
            initWithTitle:[NSString stringWithFormat:@"%@: %llu keys | %.0f WPM (peak %.0f)",
                                                     l10n("menu.session_summary"),
                                                     static_cast<unsigned long long>(
                                                         snap.session_stats.total_keystrokes),
                                                     snap.session_stats.current_wpm,
                                                     snap.session_stats.peak_wpm]
                   action:nil
            keyEquivalent:@""];
        stats_row.enabled = NO;
        [menu addItem:stats_row];
    }

    NSString* pause_key_equiv = @"";
    NSEventModifierFlags pause_mod_mask = 0;
    if (snap.toggle_hotkey_enabled) {
        typewriter::HotkeySpec hk{};
        if (typewriter::parse_hotkey(snap.toggle_hotkey, hk) && hk.valid()) {
            if (hk.key.size() == 1) {
                pause_key_equiv = [NSString stringWithUTF8String:hk.key.c_str()];
            }
            if (hk.ctrl) pause_mod_mask |= NSEventModifierFlagControl;
            if (hk.opt) pause_mod_mask |= NSEventModifierFlagOption;
            if (hk.cmd) pause_mod_mask |= NSEventModifierFlagCommand;
            if (hk.shift) pause_mod_mask |= NSEventModifierFlagShift;
        }
    }
    NSMenuItem* toggle_item = [[NSMenuItem alloc]
        initWithTitle:(snap.paused ? l10n("menu.resume") : l10n("menu.pause"))
               action:@selector(handleTogglePause:)
        keyEquivalent:pause_key_equiv];
    if (pause_key_equiv.length > 0) {
        toggle_item.keyEquivalentModifierMask = pause_mod_mask;
    }
    toggle_item.target = menu_delegate;
    [menu addItem:toggle_item];

    [menu addItem:[NSMenuItem separatorItem]];

    // Inline continuous Volume slider view
    NSMenuItem* vol_slider_item = [[NSMenuItem alloc] initWithTitle:@"VolumeSlider"
                                                             action:nil
                                                      keyEquivalent:@""];
    TypewriterVolumeSliderView* vol_view =
        [[TypewriterVolumeSliderView alloc] initWithInitialPct:snap.volume_pct
                                                         title:l10n("menu.volume")];
    Impl* raw_impl = this;
    vol_view.onChange = ^(int pct) {
        if (raw_impl->active.load(std::memory_order_acquire) && raw_impl->actions.set_volume_pct) {
            raw_impl->actions.set_volume_pct(pct);
        }
    };
    vol_slider_item.view = vol_view;
    [menu addItem:vol_slider_item];

    [menu addItem:[NSMenuItem separatorItem]];

    // Sound Pack submenu (Favorites + Categorized sections + Custom)
    const std::string& shown_pack =
        snap.effective_pack.empty() ? snap.active_pack : snap.effective_pack;
    NSMenuItem* pack_root = [[NSMenuItem alloc] initWithTitle:l10n("menu.pack")
                                                       action:nil
                                                keyEquivalent:@""];
    NSMenu* pack_menu = [[NSMenu alloc] initWithTitle:l10n("menu.pack")];

    std::vector<std::string> all_packs = {"buckling"};
    for (const auto& desc : typewriter::builtin_dsp_packs()) {
        all_packs.emplace_back(desc.id);
    }
    for (const auto& p : snap.available_packs) {
        if (std::find(all_packs.begin(), all_packs.end(), p) == all_packs.end()) {
            all_packs.push_back(p);
        }
    }

    auto is_favorite = [&](const std::string& p) {
        return std::find(snap.favorite_packs.begin(), snap.favorite_packs.end(), p) !=
               snap.favorite_packs.end();
    };
    auto add_section_header = [&](const char* lkey) {
        NSMenuItem* hdr = [[NSMenuItem alloc] initWithTitle:l10n(lkey)
                                                     action:nil
                                              keyEquivalent:@""];
        hdr.enabled = NO;
        [pack_menu addItem:hdr];
    };
    auto add_pack_item = [&](const std::string& p) {
        NSString* title = display_title_for_pack(p);
        if (is_favorite(p)) {
            title = [NSString stringWithFormat:@"* %@", title];
        }
        NSMenuItem* item = [[NSMenuItem alloc] initWithTitle:title
                                                      action:@selector(handleSelectPack:)
                                               keyEquivalent:@""];
        item.target = menu_delegate;
        item.representedObject = [NSString stringWithUTF8String:p.c_str()];
        if (p == shown_pack) {
            item.state = NSControlStateValueOn;
        }
        [pack_menu addItem:item];
    };

    std::vector<std::string> shown_favs;
    for (const auto& fav : snap.favorite_packs) {
        if (std::find(all_packs.begin(), all_packs.end(), fav) != all_packs.end()) {
            shown_favs.push_back(fav);
        }
    }
    if (!shown_favs.empty()) {
        add_section_header("menu.favorites");
        for (const auto& fav : shown_favs) {
            add_pack_item(fav);
        }
        [pack_menu addItem:[NSMenuItem separatorItem]];
    }

    struct CategorySection {
        std::string_view cat;
        const char* lkey;
        bool include_buckling;
    };
    const CategorySection sections[] = {
        {"Buckling & Clicky", "menu.cat_buckling_clicky", true},
        {"Typewriter", "menu.cat_typewriter", false},
        {"Tactile", "menu.cat_tactile", false},
        {"Linear", "menu.cat_linear", false},
        {"Topre", "menu.cat_topre", false},
    };
    bool need_sep = false;
    for (const auto& sec : sections) {
        std::vector<std::string> items;
        if (sec.include_buckling) {
            items.emplace_back("buckling");
        }
        for (const auto& desc : typewriter::builtin_dsp_packs()) {
            if (desc.category == sec.cat) {
                items.emplace_back(desc.id);
            }
        }
        if (items.empty()) {
            continue;
        }
        if (need_sep) {
            [pack_menu addItem:[NSMenuItem separatorItem]];
        }
        add_section_header(sec.lkey);
        for (const auto& p : items) {
            add_pack_item(p);
        }
        need_sep = true;
    }

    std::vector<std::string> custom_packs;
    for (const auto& p : all_packs) {
        if (p == "buckling") {
            continue;
        }
        bool is_builtin = false;
        for (const auto& desc : typewriter::builtin_dsp_packs()) {
            if (desc.id == p) {
                is_builtin = true;
                break;
            }
        }
        if (!is_builtin) {
            custom_packs.push_back(p);
        }
    }
    if (!custom_packs.empty()) {
        if (need_sep) {
            [pack_menu addItem:[NSMenuItem separatorItem]];
        }
        add_section_header("menu.cat_custom");
        for (const auto& p : custom_packs) {
            add_pack_item(p);
        }
    }

    [pack_menu addItem:[NSMenuItem separatorItem]];
    NSMenuItem* fav_toggle = [[NSMenuItem alloc]
        initWithTitle:(is_favorite(shown_pack) ? l10n("menu.fav_remove") : l10n("menu.fav_add"))
               action:@selector(handleToggleFavoritePack:)
        keyEquivalent:@""];
    fav_toggle.target = menu_delegate;
    [pack_menu addItem:fav_toggle];

    pack_root.submenu = pack_menu;
    [menu addItem:pack_root];

    // Smart Auto-Mute submenu
    NSMenuItem* smart_root = [[NSMenuItem alloc] initWithTitle:l10n("menu.auto_mute")
                                                        action:nil
                                                 keyEquivalent:@""];
    NSMenu* smart_menu = [[NSMenu alloc] initWithTitle:l10n("menu.auto_mute")];

    NSMenuItem* spk_item = [[NSMenuItem alloc] initWithTitle:l10n("menu.auto_mute_speaker")
                                                      action:@selector(handleToggleSpeakerMute:)
                                               keyEquivalent:@""];
    spk_item.target = menu_delegate;
    spk_item.state = snap.mute_on_builtin_speaker ? NSControlStateValueOn : NSControlStateValueOff;
    [smart_menu addItem:spk_item];

    NSMenuItem* mic_item = [[NSMenuItem alloc] initWithTitle:l10n("menu.auto_mute_mic")
                                                      action:@selector(handleToggleMicMute:)
                                               keyEquivalent:@""];
    mic_item.target = menu_delegate;
    mic_item.state = snap.mute_on_mic_active ? NSControlStateValueOn : NSControlStateValueOff;
    [smart_menu addItem:mic_item];

    NSMenuItem* key_item = [[NSMenuItem alloc] initWithTitle:l10n("menu.auto_mute_hotkey")
                                                      action:@selector(handleToggleHotkey:)
                                               keyEquivalent:@""];
    key_item.target = menu_delegate;
    key_item.state = snap.toggle_hotkey_enabled ? NSControlStateValueOn : NSControlStateValueOff;
    [smart_menu addItem:key_item];

    NSMenuItem* lc_item = [[NSMenuItem alloc] initWithTitle:l10n("menu.low_cut")
                                                     action:@selector(handleToggleLowCut:)
                                              keyEquivalent:@""];
    lc_item.target = menu_delegate;
    lc_item.state = snap.low_cut_enabled ? NSControlStateValueOn : NSControlStateValueOff;
    [smart_menu addItem:lc_item];

    NSString* mb_title = [NSString stringWithFormat:@"%@ (+%d dB)",
                                                    l10n("menu.media_boost"),
                                                    static_cast<int>(std::lround(snap.media_boost_db))];
    NSMenuItem* mb_item = [[NSMenuItem alloc] initWithTitle:mb_title
                                                     action:@selector(handleToggleMediaBoost:)
                                              keyEquivalent:@""];
    mb_item.target = menu_delegate;
    mb_item.state = snap.media_boost_enabled ? NSControlStateValueOn : NSControlStateValueOff;
    [smart_menu addItem:mb_item];

    if (!snap.device_name.empty()) {
        NSMenuItem* dev_info = [[NSMenuItem alloc]
            initWithTitle:[NSString stringWithUTF8String:snap.device_name.c_str()]
                   action:nil
            keyEquivalent:@""];
        dev_info.enabled = NO;
        [smart_menu addItem:dev_info];
    }

    if (!snap.active_app.empty()) {
        [smart_menu addItem:[NSMenuItem separatorItem]];
        NSMenuItem* app_info = [[NSMenuItem alloc]
            initWithTitle:[NSString stringWithFormat:@"%@: %s",
                                                     l10n("menu.active_app"),
                                                     snap.active_app.c_str()]
                   action:nil
            keyEquivalent:@""];
        app_info.enabled = NO;
        [smart_menu addItem:app_info];

        NSMenuItem* mute_app = [[NSMenuItem alloc] initWithTitle:l10n("menu.app_mute_active")
                                                          action:@selector(handleToggleMuteActiveApp:)
                                                   keyEquivalent:@""];
        mute_app.target = menu_delegate;
        mute_app.state =
            (snap.active_app_rule == "mute") ? NSControlStateValueOn : NSControlStateValueOff;
        [smart_menu addItem:mute_app];

        NSMenuItem* bind_app = [[NSMenuItem alloc] initWithTitle:l10n("menu.app_bind_pack")
                                                          action:@selector(handleBindPackActiveApp:)
                                                   keyEquivalent:@""];
        bind_app.target = menu_delegate;
        bind_app.state = (snap.active_app_has_exact_rule && snap.active_app_rule == shown_pack)
                             ? NSControlStateValueOn
                             : NSControlStateValueOff;
        [smart_menu addItem:bind_app];
    }
    smart_root.submenu = smart_menu;
    [menu addItem:smart_root];

    // Test Sound submenu
    NSMenuItem* test_root = [[NSMenuItem alloc] initWithTitle:l10n("menu.test")
                                                       action:nil
                                                keyEquivalent:@""];
    NSMenu* test_menu = [[NSMenu alloc] initWithTitle:l10n("menu.test")];
    struct TestChoice {
        const char* lkey;
        const char* category;
    };
    const TestChoice tests[] = {
        {"menu.test_preview", "preview"},
        {"menu.test_normal", "normal"},
        {"menu.test_space", "space"},
        {"menu.test_return", "return"},
    };
    for (const auto& t : tests) {
        NSMenuItem* item = [[NSMenuItem alloc]
            initWithTitle:l10n(t.lkey)
                   action:@selector(handleTestKey:)
            keyEquivalent:@""];
        item.target = menu_delegate;
        item.representedObject = [NSString stringWithUTF8String:t.category];
        [test_menu addItem:item];
    }
    test_root.submenu = test_menu;
    [menu addItem:test_root];

    [menu addItem:[NSMenuItem separatorItem]];

    NSMenuItem* prefs_item = [[NSMenuItem alloc] initWithTitle:l10n("menu.prefs")
                                                        action:@selector(handleOpenPreferences:)
                                                 keyEquivalent:@","];
    prefs_item.target = menu_delegate;
    [menu addItem:prefs_item];

    if (@available(macOS 13.0, *)) {
        SMAppService* service = [SMAppService mainAppService];
        const SMAppServiceStatus st = service.status;
        NSString* login_title = (st == SMAppServiceStatusRequiresApproval)
                                    ? l10n("menu.login_approve")
                                    : l10n("menu.login");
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
        initWithTitle:(snap.cg_granted ? l10n("menu.perm_open") : l10n("menu.perm_grant"))
               action:@selector(handleOpenPermissions:)
        keyEquivalent:@""];
    perm_item.target = menu_delegate;
    [menu addItem:perm_item];

    NSMenuItem* reload_item = [[NSMenuItem alloc] initWithTitle:l10n("menu.reload")
                                                         action:@selector(handleReload:)
                                                  keyEquivalent:@""];
    reload_item.target = menu_delegate;
    [menu addItem:reload_item];

    NSMenuItem* update_item = [[NSMenuItem alloc] initWithTitle:l10n("menu.updates")
                                                         action:@selector(handleCheckUpdates:)
                                                  keyEquivalent:@""];
    update_item.target = menu_delegate;
    [menu addItem:update_item];

    [menu addItem:[NSMenuItem separatorItem]];

    NSMenuItem* quit_item = [[NSMenuItem alloc] initWithTitle:l10n("menu.quit")
                                                       action:@selector(handleQuit:)
                                                keyEquivalent:@"q"];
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
