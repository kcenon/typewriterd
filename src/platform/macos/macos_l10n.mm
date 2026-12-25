#include "platform/macos/macos_l10n.hpp"

#include <cstring>

namespace typewriter::macos {

bool is_korean_locale() {
    static const bool cached = []() -> bool {
        NSArray<NSString*>* langs = [NSLocale preferredLanguages];
        if (langs.count > 0 && langs[0] != nil) {
            return [langs[0] hasPrefix:@"ko"] == YES;
        }
        return false;
    }();
    return cached;
}

NSString* l10n(const char* key) {
    if (!key) {
        return @"";
    }
    struct Entry {
        const char* key;
        NSString* en;
        NSString* ko;
    };
    static const Entry kTable[] = {
        {"state.active", @"Active", @"\uD65C\uC131\uD654"},
        {"state.paused", @"Paused", @"\uC77C\uC2DC\uC815\uC9C0"},
        {"state.disabled", @"Disabled", @"\uBE44\uD65C\uC131\uD654"},
        {"state.secure_input", @"Paused (Secure Input)", @"\uC77C\uC2DC\uC815\uC9C0 (\uBCF4\uC548 \uC785\uB825)"},
        {"state.input_required", @"Input Monitoring Required", @"\uC785\uB825 \uBAA8\uB2C8\uD130\uB9C1 \uAD8C\uD55C \uD544\uC694"},
        {"state.builtin_speaker", @"Muted (Built-in Speaker)", @"\uC74C\uC18C\uAC70 (\uB0B4\uC7A5 \uC2A4\uD53C\uCEE4)"},
        {"state.mic_active", @"Muted (Mic Active)", @"\uC74C\uC18C\uAC70 (\uB9C8\uC774\uD06C \uC0AC\uC6A9 \uC911)"},
        {"state.app_rule", @"Muted (App Rule)", @"\uC74C\uC18C\uAC70 (\uC571 \uADDC\uCE59)"},
        {"state.perm_readd_hint", @"If rebuilt: remove (-) and re-add (+) app in Input Monitoring", @"\uC7AC\uBE4C\uB4DC \uC2DC \uC785\uB825 \uBAA8\uB2C8\uD130\uB9C1\uC5D0\uC11C (-) \uC0AD\uC81C \uD6C4 (+)\uB85C \uC7AC\uB4F1\uB85D"},
        {"menu.pause", @"Pause Sound", @"\uC18C\uB9AC \uC77C\uC2DC\uC815\uC9C0"},
        {"menu.resume", @"Resume Sound", @"\uC18C\uB9AC \uB2E4\uC2DC \uCF1C\uAE30"},
        {"menu.pack", @"Sound Pack", @"\uC0AC\uC6B4\uB4DC \uD329"},
        {"menu.favorites", @"Favorites", @"\uC990\uACA8\uCC3E\uAE30"},
        {"menu.fav_add", @"Add Current Pack to Favorites", @"\uD604\uC7AC \uD329\uC744 \uC990\uACA8\uCC3E\uAE30\uC5D0 \uCD94\uAC00"},
        {"menu.fav_remove", @"Remove Current Pack from Favorites", @"\uD604\uC7AC \uD329\uC744 \uC990\uACA8\uCC3E\uAE30\uC5D0\uC11C \uC81C\uAC70"},
        {"menu.cat_buckling_clicky", @"Buckling & Clicky", @"\uBC84\uD074\uB9C1 \uBC0F \uD074\uB9AD\uD0A4"},
        {"menu.cat_typewriter", @"Typewriter", @"\uD0C0\uC790\uAE30"},
        {"menu.cat_tactile", @"Tactile", @"\uD0DD\uD0C0\uC77C"},
        {"menu.cat_linear", @"Linear", @"\uB9AC\uB2C8\uC5B4"},
        {"menu.cat_topre", @"Topre", @"\uD1A0\uD504\uB808"},
        {"menu.cat_custom", @"Custom Packs", @"\uC0AC\uC6A9\uC790 \uC815\uC758 \uD329"},
        {"menu.volume", @"Volume", @"\uBCFC\uB968"},
        {"menu.auto_mute", @"Smart Auto-Mute", @"\uC2A4\uB9C8\uD2B8 \uC790\uB3D9 \uC74C\uC18C\uAC70"},
        {"menu.auto_mute_speaker", @"Mute on Built-in Speaker", @"\uB0B4\uC7A5 \uC2A4\uD53C\uCEE4 \uC804\uD658 \uC2DC \uC790\uB3D9 \uC74C\uC18C\uAC70"},
        {"menu.auto_mute_mic", @"Mute When Mic Active", @"\uB9C8\uC774\uD06C \uC0AC\uC6A9 \uC2DC \uC790\uB3D9 \uC74C\uC18C\uAC70"},
        {"menu.auto_mute_hotkey", @"Global Mute Hotkey (Ctrl+Opt+Cmd+M)", @"\uC804\uC5ED \uC74C\uC18C\uAC70 \uB2E8\uCD95\uD0A4 (Ctrl+Opt+Cmd+M)"},
        {"menu.active_app", @"Active App", @"\uD604\uC7AC \uC571"},
        {"menu.app_mute_active", @"Mute Active App", @"\uD604\uC7AC \uC571 \uC790\uB3D9 \uC74C\uC18C\uAC70"},
        {"menu.app_bind_pack", @"Use Current Pack for Active App", @"\uD604\uC7AC \uC571\uC5D0 \uC774 \uD329 \uACE0\uC815"},
        {"menu.low_cut", @"Low-Cut Filter (~140 Hz)", @"\uC800\uC5ED \uCEF7 \uD544\uD130 (~140Hz)"},
        {"menu.media_boost", @"Auto-Boost During Music", @"\uC74C\uC545 \uC7AC\uC0DD \uC2DC \uC790\uB3D9 \uBCFC\uB968 \uBD80\uC2A4\uD2B8"},
        {"menu.media_playing", @"Media Playing (Boost Active)", @"\uBBF8\uB514\uC5B4 \uC7AC\uC0DD \uC911 (\uBD80\uC2A4\uD2B8 \uD65C\uC131)"},
        {"menu.audio_hogged", @"Audio Output Locked (Exclusive/Hog Mode)", @"\uCD9C\uB825 \uC7A5\uCE58 \uB3C5\uC810 \uC810\uC720 \uC911 (Hog Mode)"},
        {"menu.session_summary", @"Session", @"\uC138\uC158"},
        {"menu.test", @"Test Sound", @"\uC18C\uB9AC \uD14C\uC2A4\uD2B8"},
        {"menu.test_preview", @"Typing Rhythm Preview", @"\uD0C0\uC774\uD551 \uB9AC\uB4EC \uBBF8\uB9AC\uB4E3\uAE30"},
        {"menu.test_normal", @"Normal Key", @"\uC77C\uBC18 \uD0A4"},
        {"menu.test_space", @"Spacebar", @"\uC2A4\uD398\uC774\uC2A4\uBC14"},
        {"menu.test_return", @"Return", @"\uB9AC\uD134(Return)"},
        {"menu.login", @"Launch at Login", @"\uB85C\uADF8\uC778 \uC2DC \uC790\uB3D9 \uC2E4\uD589"},
        {"menu.login_approve", @"Launch at Login (Approve in Settings...)", @"\uB85C\uADF8\uC778 \uC2DC \uC790\uB3D9 \uC2E4\uD589 (\uC2DC\uC2A4\uD15C \uC124\uC815 \uC2B9\uC778 \uD544\uC694...)"},
        {"menu.perm_open", @"Input Monitoring Settings...", @"\uC785\uB825 \uBAA8\uB2C8\uD130\uB9C1 \uC124\uC815..."},
        {"menu.perm_grant", @"Grant Input Monitoring Permission...", @"\uC785\uB825 \uBAA8\uB2C8\uD130\uB9C1 \uAD8C\uD55C \uD5C8\uC6A9..."},
        {"menu.prefs", @"Preferences...", @"\uD658\uACBD\uC124\uC815..."},
        {"menu.reload", @"Reload Configuration", @"\uC124\uC815 \uB2E4\uC2DC \uBD88\uB7EC\uC624\uAE30"},
        {"menu.updates", @"Check for Updates...", @"\uC5C5\uB370\uC774\uD2B8 \uD655\uC778..."},
        {"menu.quit", @"Quit TypewriterDaemon", @"TypewriterDaemon \uC885\uB8CC"},
        {"tab.audio", @"Audio & Device", @"\uC624\uB514\uC624 \uBC0F \uC7A5\uCE58"},
        {"tab.rules", @"Smart Rules & Hotkeys", @"\uC2A4\uB9C8\uD2B8 \uADDC\uCE59 \uBC0F \uB2E8\uCD95\uD0A4"},
        {"tab.session", @"Session & Updates", @"\uC138\uC158 \uBC0F \uC5C5\uB370\uC774\uD2B8"},
        {"prefs.title", @"TypewriterDaemon Preferences", @"TypewriterDaemon \uD658\uACBD\uC124\uC815"},
        {"prefs.pack", @"Sound Pack:", @"\uC0AC\uC6B4\uB4DC \uD329:"},
        {"prefs.volume", @"Master Volume:", @"\uB9C8\uC2A4\uD130 \uBCFC\uB968:"},
        {"prefs.pitch", @"Pitch Shift:", @"\uD53C\uCE58(\uC74C\uB192\uC774):"},
        {"prefs.tone", @"Tone Balance:", @"\uD1A4 \uBC38\uB7F0\uC2A4(\uC74C\uC0C9):"},
        {"prefs.preview", @"Preview", @"\uBBF8\uB9AC\uB4E3\uAE30"},
        {"prefs.keyup", @"Enable Key-Up Release Sounds", @"\uD0A4 \uB5C4 \uB54C(Key-Up) \uC18C\uB9AC \uCF1C\uAE30"},
        {"prefs.keyup_gain", @"Key-Up Gain:", @"Key-Up \uBCFC\uB968 \uBE44\uC728:"},
        {"prefs.repeat", @"Enable Auto-Repeat Sounds", @"\uD0A4 \uAE38\uAC8C \uB204\uB974\uAE30 \uBC18\uBCF5(Auto-Repeat)"},
        {"prefs.repeat_hz", @"Max Repeat Rate (Hz):", @"\uCD5C\uB300 \uBC18\uBCF5 \uC18D\uB3C4(Hz):"},
        {"prefs.pan", @"Stereo Panning Width:", @"\uC2A4\uD14C\uB808\uC624 \uC88C\uC6B0 \uD32C \uAC15\uB3C4:"},
        {"prefs.velocity", @"Velocity Dynamics:", @"\uD0C0\uC774\uD551 \uC18D\uB3C4 \uB2E4\uC774\uB098\uBBF9\uC2A4:"},
        {"prefs.resonance", @"Desk Room Resonance:", @"\uCC45\uC0C1 \uACF5\uAC04\uAC10(Room Resonance):"},
        {"prefs.low_cut", @"Low-Cut Filter (~140 Hz, Reduce Speaker Boom)", @"\uC800\uC5ED \uCEF7 \uD544\uD130(~140Hz, \uB0B4\uC7A5 \uC2A4\uD53C\uCEE4 \uBD80\uBC0D \uC5B5\uC81C)"},
        {"prefs.media_boost", @"Auto-Boost & Clarify During Music/Media Playback", @"\uC74C\uC545\u00B7\uBBF8\uB514\uC5B4 \uC7AC\uC0DD \uC911 \uC790\uB3D9 \uBCFC\uB968/\uBA85\uB8CC\uB3C4 \uBCF4\uC815"},
        {"prefs.media_boost_db", @"Media Playback Boost:", @"\uBBF8\uB514\uC5B4 \uC7AC\uC0DD \uBD80\uC2A4\uD2B8:"},
        {"prefs.device_profiles", @"Remember Pack & Audio Profile per Output Device", @"\uCD9C\uB825 \uC7A5\uCE58\uBCC4 \uD329\u00B7\uBCFC\uB968\u00B7\uACF5\uAC04\uAC10\u00B7\uD544\uD130 \uC790\uB3D9 \uAE30\uC5B5"},
        {"prefs.active_device", @"Active Device:", @"\uD604\uC7AC \uCD9C\uB825 \uC7A5\uCE58:"},
        {"prefs.normalize", @"Normalize Custom Sound Packs", @"\uC678\uBD80 \uC0AC\uC6B4\uB4DC \uD329 \uBCFC\uB968 \uC790\uB3D9 \uC815\uADDC\uD654"},
        {"prefs.bell", @"Margin Bell Mode:", @"\uB9C8\uC9C4 \uBCA8 \uBAA8\uB4DC:"},
        {"prefs.margin_col", @"Column:", @"\uCEEC\uB7FC:"},
        {"prefs.idle", @"Auto-Idle Suspend:", @"\uBB34\uC74C \uC2DC \uC808\uC804 \uB300\uAE30(Auto-Idle):"},
        {"prefs.hotkey", @"Enable Toggle Mute Hotkey", @"\uC804\uC5ED \uC74C\uC18C\uAC70 \uD1A0\uAE00 \uB2E8\uCD95\uD0A4 \uD65C\uC131\uD654"},
        {"prefs.app_rules", @"Per-App Rules (Bundle ID only):", @"\uC571\uBCC4 \uC790\uB3D9 \uADDC\uCE59 (Bundle ID\uB9CC \uC0AC\uC6A9):"},
        {"prefs.running_apps", @"Pick Running App...", @"\uC2E4\uD589 \uC911\uC778 \uC571 \uC120\uD0DD..."},
        {"prefs.bundle_id", @"Bundle ID / Prefix*:", @"Bundle ID / \uC811\uB450\uC0AC*:"},
        {"prefs.rule_action", @"Action:", @"\uB3D9\uC791:"},
        {"prefs.rule_mute", @"Auto-Mute (mute)", @"\uC790\uB3D9 \uC74C\uC18C\uAC70 (mute)"},
        {"prefs.add_rule", @"Add / Update", @"\uCD94\uAC00 / \uC218\uC815"},
        {"prefs.remove_rule", @"Remove Selected", @"\uC120\uD0DD \uC0AD\uC81C"},
        {"prefs.hotkeys_title", @"Custom Global Hotkeys:", @"\uC804\uC5ED \uB2E8\uCD95\uD0A4 \uC124\uC815:"},
        {"prefs.toggle_hotkey", @"Toggle Mute Hotkey:", @"\uC74C\uC18C\uAC70 \uD1A0\uAE00 \uB2E8\uCD95\uD0A4:"},
        {"prefs.next_pack_hotkey", @"Next Sound Pack Hotkey:", @"\uB2E4\uC74C \uC0AC\uC6B4\uB4DC \uD329 \uC21C\uD658 \uB2E8\uCD95\uD0A4:"},
        {"prefs.record", @"Record...", @"\uD0A4 \uC785\uB825 \uB179\uC74C..."},
        {"prefs.press_keys", @"Press shortcut (Esc cancels)...", @"\uC6D0\uD558\uB294 \uB2E8\uCD95\uD0A4\uB97C \uB204\uB974\uC138\uC694 (Esc \uCDE8\uC18C)..."},
        {"prefs.clear", @"Clear", @"\uD574\uC81C"},
        {"prefs.stats_title", @"Session Typing Stats (Memory-Only, Never Saved):", @"\uC138\uC158 \uD0C0\uAC74 \uD1B5\uACC4 (\uBA54\uBAA8\uB9AC \uC804\uC6A9, \uB514\uC2A4\uD06C \uBBF8\uC800\uC7A5):"},
        {"prefs.stats_total", @"Total Keystrokes:", @"\uCD1D \uD0C0\uAC74 \uC218:"},
        {"prefs.stats_wpm", @"Current WPM (60s window):", @"\uD604\uC7AC \uC18D\uB3C4 (60\uCD08 \uD3C9\uADE0):"},
        {"prefs.stats_peak", @"Peak WPM:", @"\uCD5C\uACE0 \uC18D\uB3C4:"},
        {"prefs.stats_packs", @"Pack Usage:", @"\uD329\uBCC4 \uC0AC\uC6A9 \uD69F\uC218:"},
        {"prefs.show_stats_menu", @"Show Session Summary in Menu Bar", @"\uBA54\uB274\uBC14\uC5D0 \uC138\uC158 \uD0C0\uAC74 \uC694\uC57D \uD45C\uC2DC"},
        {"prefs.reset_stats", @"Reset Session Stats", @"\uD1B5\uACC4 \uCD08\uAE30\uD654"},
        {"prefs.open_packs", @"Open Packs Folder", @"\uD329 \uD3F4\uB354 \uC5F4\uAE30"},
        {"prefs.import_pack", @"Import Pack...", @"\uD329 \uAC00\uC838\uC624\uAE30..."},
        {"prefs.import_title", @"Import Sound Pack", @"\uC0AC\uC6B4\uB4DC \uD329 \uAC00\uC838\uC624\uAE30"},
        {"prefs.import_prompt", @"Select a Mechvibes v1/v2 or Bucklespring sound pack folder.", @"Mechvibes v1/v2 \uB610\uB294 Bucklespring \uC0AC\uC6B4\uB4DC \uD329 \uD3F4\uB354\uB97C \uC120\uD0DD\uD558\uC138\uC694."},
        {"prefs.import_ok", @"Sound pack imported and activated", @"\uC0AC\uC6B4\uB4DC \uD329\uC744 \uAC00\uC838\uC640 \uD65C\uC131\uD654\uD588\uC2B5\uB2C8\uB2E4"},
        {"prefs.import_failed", @"Failed to import sound pack", @"\uC0AC\uC6B4\uB4DC \uD329 \uAC00\uC838\uC624\uAE30\uC5D0 \uC2E4\uD328\uD588\uC2B5\uB2C8\uB2E4"},
        {"prefs.updates", @"Check for Updates...", @"\uC5C5\uB370\uC774\uD2B8 \uD655\uC778..."},
        {"prefs.reload", @"Reload Config", @"\uC124\uC815 \uB2E4\uC2DC \uBD88\uB7EC\uC624\uAE30"},
        {"prefs.save", @"Save & Apply", @"\uC800\uC7A5 \uBC0F \uC801\uC6A9"},
        {"prefs.close", @"Close", @"\uB2EB\uAE30"},
        {"update.title", @"TypewriterDaemon Update Check", @"TypewriterDaemon \uC5C5\uB370\uC774\uD2B8 \uD655\uC778"},
        {"update.up_to_date", @"You are running the latest version.", @"\uD604\uC7AC \uCD5C\uC2E0 \uBC84\uC804\uC785\uB2C8\uB2E4."},
        {"update.available", @"A new release is available", @"\uC0C8 \uBC84\uC804\uC744 \uC0AC\uC6A9\uD560 \uC218 \uC788\uC2B5\uB2C8\uB2E4"},
        {"update.open", @"Open Release Page", @"\uB9B4\uB9AC\uC2A4 \uD398\uC774\uC9C0 \uC5F4\uAE30"},
        {"update.ok", @"OK", @"\uD655\uC778"},
        {"update.failed", @"Could not check for updates.", @"\uC5C5\uB370\uC774\uD2B8 \uC815\uBCF4\uB97C \uAC00\uC838\uC624\uC9C0 \uBABB\uD588\uC2B5\uB2C8\uB2E4."},
    };

    const bool ko = is_korean_locale();
    for (const auto& entry : kTable) {
        if (std::strcmp(entry.key, key) == 0) {
            return ko ? entry.ko : entry.en;
        }
    }
    return [NSString stringWithUTF8String:key];
}

}  // namespace typewriter::macos
