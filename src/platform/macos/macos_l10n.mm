#include "platform/macos/macos_l10n.hpp"
#include "typewriter/core/l10n_table.hpp"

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
    const char* text = typewriter::lookup_l10n_utf8(key, is_korean_locale());
    NSString* ns = [NSString stringWithUTF8String:text];
    return ns ? ns : @"";
}

}  // namespace typewriter::macos
