// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <charconv>
#include <cstddef>
#include <string_view>

#include <QtGlobal>

namespace PhosphorPlacementDBus::detail {

/// Parse the decimal `PPid:` value from Linux `/proc/<pid>/status` text without
/// allocating. Returns 0 when the line is missing, malformed, or overflows uint.
inline uint parseParentPidFromStatus(std::string_view statusText) noexcept
{
    constexpr std::string_view kPrefix = "PPid:";
    auto isAsciiSpace = [](char c) noexcept {
        return c == ' ' || c == '\t' || c == '\r' || c == '\v' || c == '\f';
    };

    std::size_t pos = 0;
    while (pos < statusText.size()) {
        const std::size_t nl = statusText.find('\n', pos);
        const std::string_view line =
            (nl == std::string_view::npos) ? statusText.substr(pos) : statusText.substr(pos, nl - pos);
        if (line.starts_with(kPrefix)) {
            std::string_view field = line.substr(kPrefix.size());
            while (!field.empty() && isAsciiSpace(field.front())) {
                field.remove_prefix(1);
            }
            while (!field.empty() && isAsciiSpace(field.back())) {
                field.remove_suffix(1);
            }
            if (field.empty()) {
                return 0;
            }
            for (const char c : field) {
                if (c < '0' || c > '9') {
                    return 0;
                }
            }
            uint parent = 0;
            const auto [ptr, ec] = std::from_chars(field.data(), field.data() + field.size(), parent);
            return (ec == std::errc{} && ptr == field.data() + field.size()) ? parent : 0;
        }
        if (nl == std::string_view::npos) {
            break;
        }
        pos = nl + 1;
    }
    return 0;
}

} // namespace PhosphorPlacementDBus::detail
