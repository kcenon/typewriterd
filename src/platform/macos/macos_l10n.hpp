#pragma once

#import <Foundation/Foundation.h>

namespace typewriter::macos {

[[nodiscard]] bool is_korean_locale();
[[nodiscard]] NSString* l10n(const char* key);

}  // namespace typewriter::macos
