/**
 * @file fscpumicrocode.h
 * @brief Decode and format CPU microcode revisions.
 *
 * $LicenseInfo:firstyear=2026&license=fsviewerlgpl$
 * Phoenix Firestorm Viewer Source Code
 * Copyright (C) 2026, The Phoenix Firestorm Project, Inc.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation;
 * version 2.1 of the License only.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
 *
 * The Phoenix Firestorm Project, Inc., 1831 Oakwood Drive, Fairmont, Minnesota 56031-3225 USA
 * https://www.firestormviewer.org
 * $/LicenseInfo$
 */

#ifndef FS_FSCPUMICROCODE_H
#define FS_FSCPUMICROCODE_H

#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace FSCpuMicrocode
{
    inline std::uint32_t decodeWindowsRevision(const std::array<std::uint32_t, 2>& words,
                                               std::size_t size)
    {
        if (size == sizeof(words[0]))
        {
            return words[0];
        }
        // Legacy registry values store Intel revisions in the high DWORD and AMD
        // revisions in the low DWORD. Only one of the two should be populated.
        if (size == 2 * sizeof(words[0]) && !(words[0] && words[1]))
        {
            return words[0] | words[1];
        }
        return 0;
    }

    inline std::uint32_t parseLinuxRevision(std::string_view value)
    {
        constexpr std::string_view whitespace = " \t\r\n";
        const auto start = value.find_first_not_of(whitespace);
        if (start == std::string_view::npos)
        {
            return 0;
        }
        value = value.substr(start, value.find_last_not_of(whitespace) - start + 1);
        if (!value.starts_with("0x") && !value.starts_with("0X"))
        {
            return 0;
        }
        value.remove_prefix(2);
        const auto end = value.data() + value.size();
        std::uint32_t revision = 0;
        const auto result = std::from_chars(value.data(), end, revision, 16);
        return result.ec == std::errc{} && result.ptr == end ? revision : 0;
    }

    inline std::string formatRevision(std::uint32_t revision)
    {
        if (!revision)
        {
            return {};
        }
        char hex[10] = {'0', 'x'}; // Prefix plus up to eight hexadecimal digits.
        const auto result = std::to_chars(hex + 2, hex + sizeof(hex), revision, 16);
        return std::string(hex, result.ptr);
    }
}

#endif
