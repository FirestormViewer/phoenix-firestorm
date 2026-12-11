/**
 * @file fsdefaultsfilter.h
 * @brief Screening of the setting defaults downloaded from the Firestorm server.
 *
 * $LicenseInfo:firstyear=2025&license=fsviewerlgpl$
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
 * http://www.firestormviewer.org
 * $/LicenseInfo$
 */

#ifndef FS_DEFAULTSFILTER_H
#define FS_DEFAULTSFILTER_H

#include "llsd.h"
#include <string>

class LLControlGroup;

namespace FSDefaultsFilter
{
    // True if a downloaded file may not change the default of this setting. This is a deny-list: it
    // names the kinds of setting that decide where the viewer connects, whether it verifies who it is
    // talking to, which programs or files it uses, and where it logs in. Anything that matches is left
    // at the value shipped with the viewer. A setting that is security relevant but not matched here is
    // NOT protected, so extend the list in the .cpp when adding such a setting.
    bool isDenied(const std::string& name);

    // Returns the entries of the downloaded settings map that are safe to apply: not denied, well formed,
    // with a type that matches the setting of that name if the setting already exists.
    LLSD filter(const LLSD& downloaded, LLControlGroup& group);

    // Reads a downloaded defaults file, drops what filter() rejects and applies the rest as defaults.
    // A file that is missing, unreadable or malformed is ignored. Returns true if anything was applied.
    bool loadDownloadedDefaults(const std::string& filename, LLControlGroup& group);
}

#endif // FS_DEFAULTSFILTER_H
