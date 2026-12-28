/**
 * @file llprocessor_test.cpp
 * @date 2010-06-01
 *
 * $LicenseInfo:firstyear=2010&license=viewerlgpl$
 * Second Life Viewer Source Code
 * Copyright (C) 2010, Linden Research, Inc.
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
 * Linden Research, Inc., 945 Battery Street, San Francisco, CA  94111  USA
 * $/LicenseInfo$
 */

#include "linden_common.h"
#include "../test/lltut.h"

#include "../llprocessor.h"
#include "../fscpumicrocode.h" // <FS:Beq/> Test CPU microcode revision formats.


namespace tut
{
    struct processor
    {
    };

    typedef test_group<processor> processor_t;
    typedef processor_t::object processor_object_t;
    tut::processor_t tut_processor("LLProcessor");

    template<> template<>
    void processor_object_t::test<1>()
    {
        set_test_name("LLProcessorInfo regression test");

        LLProcessorInfo pi;
        F64 freq =  pi.getCPUFrequency();
        //bool sse =  pi.hasSSE();
        //bool sse2 = pi.hasSSE2();
        //bool alitvec = pi.hasAltivec();
        std::string family = pi.getCPUFamilyName();
        std::string brand =  pi.getCPUBrandName();
        //std::string steam =  pi.getCPUFeatureDescription();

        ensure_not_equals("Unknown Brand name", brand, "Unknown");
        ensure_not_equals("Unknown Family name", family, "Unknown");
        ensure("Reasonable CPU Frequency > 100 && < 10000", freq > 100 && freq < 10000);
    }

    // <FS:Beq> Validate microcode formats independently of the test host.
    template<> template<>
    void processor_object_t::test<2>()
    {
        set_test_name("Decode Windows microcode revision formats");
        using FSCpuMicrocode::decodeWindowsRevision;
        ensure_equals("Current 32-bit value", decodeWindowsRevision({0x133, 0}, 4), 0x133u);
        ensure_equals("Legacy Intel high DWORD", decodeWindowsRevision({0, 0x133}, 8), 0x133u);
        ensure_equals("Legacy AMD low DWORD", decodeWindowsRevision({0x80000042, 0}, 8), 0x80000042u);
        ensure_equals("Zero revision", decodeWindowsRevision({0, 0}, 8), 0u);
        ensure_equals("Missing data", decodeWindowsRevision({0x133, 0}, 0), 0u);
        ensure_equals("Truncated value", decodeWindowsRevision({0x133, 0}, 3), 0u);
        ensure_equals("Oversized value", decodeWindowsRevision({0x133, 0}, 12), 0u);
        ensure_equals("Ambiguous legacy value", decodeWindowsRevision({0x133, 0x12f}, 8), 0u);
    }

    template<> template<>
    void processor_object_t::test<3>()
    {
        set_test_name("Parse Linux and format hexadecimal microcode revisions");
        using FSCpuMicrocode::formatRevision;
        using FSCpuMicrocode::parseLinuxRevision;
        ensure_equals("Kernel text format", parseLinuxRevision(" 0x133\n"), 0x133u);
        ensure_equals("Unsigned high bit", parseLinuxRevision("0X800000AB"), 0x800000abu);
        ensure_equals("Missing data", parseLinuxRevision(" \n"), 0u);
        ensure_equals("Missing digits", parseLinuxRevision("0x"), 0u);
        ensure_equals("Invalid characters", parseLinuxRevision("0x133junk"), 0u);
        ensure_equals("Unsigned overflow", parseLinuxRevision("0x100000000"), 0u);
        ensure_equals("Canonical revision", formatRevision(0x133), std::string("0x133"));
        ensure_equals("High-bit revision", formatRevision(0xffffffff), std::string("0xffffffff"));
        ensure("Zero is unavailable", formatRevision(0).empty());
    }
    // </FS:Beq>
}
