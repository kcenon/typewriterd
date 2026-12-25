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
        {"menu.pause", @"Pause Sound", @"\uC18C\uB9AC \uC77C\uC2DC\uC815\uC9C0"},
        {"menu.resume", @"Resume Sound", @"\uC18C\uB9AC \uB2E4\uC2DC \uCF1C\uAE30"},
        {"menu.pack", @"Sound Pack", @"\uC0AC\uC6B4\uB4DC \uD329"},
        {"menu.volume", @"Volume", @"\uBCFC\uB968"},
        {"menu.auto_mute", @"Smart Auto-Mute", @"\uC2A4\uB9C8\uD2B8 \uC790\uB3D9 \uC74C\uC18C\uAC70"},
        {"menu.auto_mute_speaker", @"Mute on Built-in Speaker", @"\uB0B4\uC7A5 \uC2A4\uD53C\uCEE4 \uC804\uD658 \uC2DC \uC790\uB3D9 \uC74C\uC18C\uAC70"},
        {"menu.auto_mute_mic", @"Mute When Mic Active", @"\uB9C8\uC774\uD06C \uC0AC\uC6A9 \uC2DC \uC790\uB3D9 \uC74C\uC18C\uAC70"},
        {"menu.auto_mute_hotkey", @"Global Mute Hotkey (Ctrl+Opt+Cmd+M)", @"\uC804\uC5ED \uC74C\uC18C\uAC70 \uB2E8\uCD95\uD0A4 (Ctrl+Opt+Cmd+M)"},
        {"menu.active_app", @"Active App", @"\uD604\uC7AC \uC571"},
        {"menu.test", @"Test Sound", @"\uC18C\uB9AC \uD14C\uC2A4\uD2B8"},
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
        {"prefs.title", @"TypewriterDaemon Preferences", @"TypewriterDaemon \uD658\uACBD\uC124\uC815"},
        {"prefs.pack", @"Sound Pack:", @"\uC0AC\uC6B4\uB4DC \uD329:"},
        {"prefs.volume", @"Master Volume:", @"\uB9C8\uC2A4\uD130 \uBCFC\uB968:"},
        {"prefs.keyup", @"Enable Key-Up Release Sounds", @"\uD0A4 \uB5C4 \uB54C(Key-Up) \uC18C\uB9AC \uCF1C\uAE30"},
        {"prefs.keyup_gain", @"Key-Up Gain:", @"Key-Up \uBCFC\uB968 \uBE44\uC728:"},
        {"prefs.repeat", @"Enable Auto-Repeat Sounds", @"\uD0A4 \uAE38\uAC8C \uB204\uB974\uAE30 \uBC18\uBCF5(Auto-Repeat)"},
        {"prefs.repeat_hz", @"Max Repeat Rate (Hz):", @"\uCD5C\uB300 \uBC18\uBCF5 \uC18D\uB3C4(Hz):"},
        {"prefs.pan", @"Stereo Panning Width:", @"\uC2A4\uD14C\uB808\uC624 \uC88C\uC6B0 \uD32C \uAC15\uB3C4:"},
        {"prefs.velocity", @"Velocity Dynamics:", @"\uD0C0\uC774\uD551 \uC18D\uB3C4 \uB2E4\uC774\uB098\uBBF9\uC2A4:"},
        {"prefs.resonance", @"Desk Room Resonance:", @"\uCC45\uC0C1 \uACF5\uAC04\uAC10(Room Resonance):"},
        {"prefs.normalize", @"Normalize Custom Sound Packs", @"\uC678\uBD80 \uC0AC\uC6B4\uB4DC \uD329 \uBCFC\uB968 \uC790\uB3D9 \uC815\uADDC\uD654"},
        {"prefs.bell", @"Margin Bell Mode:", @"\uB9C8\uC9C4 \uBCA8 \uBAA8\uB4DC:"},
        {"prefs.margin_col", @"Column:", @"\uCEEC\uB7FC:"},
        {"prefs.idle", @"Auto-Idle Suspend:", @"\uBB34\uC74C \uC2DC \uC808\uC804 \uB300\uAE30(Auto-Idle):"},
        {"prefs.hotkey", @"Global Mute Hotkey (Ctrl+Opt+Cmd+M)", @"\uC804\uC5ED \uC74C\uC18C\uAC70 \uB2E8\uCD95\uD0A4 (Ctrl+Opt+Cmd+M)"},
        {"prefs.open_packs", @"Open Packs Folder", @"\uD329 \uD3F4\uB354 \uC5F4\uAE30"},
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
