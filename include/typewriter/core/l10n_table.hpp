#pragma once

namespace typewriter {

// Returns a UTF-8 localized string for the given key (English or Korean).
// Falls back to returning `key` if unknown, or "" if null.
[[nodiscard]] const char* lookup_l10n_utf8(const char* key, bool korean) noexcept;

}  // namespace typewriter
