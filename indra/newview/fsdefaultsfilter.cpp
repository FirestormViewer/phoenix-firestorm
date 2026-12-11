/**
 * @file fsdefaultsfilter.cpp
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

#include "linden_common.h"

#include "fsdefaultsfilter.h"

#include "llcontrol.h"
#include "llfile.h"
#include "llsdserialize.h"

namespace
{
    // A setting is denied if its name contains any of these (compared case-insensitively). The fragments
    // deliberately over-match: wrongly denying a setting only means the server cannot change its default,
    // wrongly allowing one could let a forged file redirect the viewer.
    const char* const DENIED_FRAGMENTS[] = {
        "proxy",        // Socks5Proxy*, BrowserProxy*, HttpProxyType
        "ssl",          // NoVerifySSLCert, BrowserIgnoreSSLCertErrors
        "cert",         // CertStore
        "url",          // every setting holding a web address, GridListDownloadURL, MapServerURL, ...
        "uri",          // CmdLineLoginURI, CmdLineHelperURI, Vivox*URI
        "login",        // LoginPage, AutoLogin, UserLoginInfo, ForceLoginURL
        "password",     // RememberPassword
        "grid",         // CurrentGrid, CmdLineGridChoice, GridListDownload
        "host",         // VoiceHost, CrashHostUrl, Socks5ProxyHost
        "server",       // MapServerURL, ServerChoice
        "cmdline",      // CmdLine* settings that stand in for command line options
        "browser",      // Browser* web view security switches, DisableExternalBrowser
        "editor",       // ExternalEditor
        "leap",         // LeapCommand: a program the viewer starts
        "websocket",    // ExternalWebsocketSync*: a local server the script editor talks to
        "download",     // GridListDownload
        "location",     // CacheLocation, FSSoundCacheLocation: where files are kept
        "directory",    // VivoxLogDirectory, FSFilePicker*Directory
        "dirname",      // DiskCacheDirName
        "logfile",      // VoiceLogFile
        "backuppath",   // SettingsBackupPath
        "fsdata",       // FSdataQAtest: which server directory the data comes from
    };
}

namespace FSDefaultsFilter
{
bool isDenied(const std::string& name)
{
    std::string lower(name);
    LLStringUtil::toLower(lower);
    for (const char* fragment : DENIED_FRAGMENTS)
    {
        if (lower.find(fragment) != std::string::npos)
        {
            return true;
        }
    }
    return false;
}

LLSD filter(const LLSD& downloaded, LLControlGroup& group)
{
    LLSD accepted = LLSD::emptyMap();
    if (!downloaded.isMap())
    {
        LL_WARNS("fsdata") << "Downloaded defaults are not a settings map, ignoring them" << LL_ENDL;
        return accepted;
    }

    for (LLSD::map_const_iterator it = downloaded.beginMap(); it != downloaded.endMap(); ++it)
    {
        const std::string& name  = it->first;
        const LLSD&        entry = it->second;

        if (isDenied(name))
        {
            LL_WARNS("fsdata") << "Downloaded defaults may not change " << name << ", ignoring it" << LL_ENDL;
            continue;
        }
        if (!entry.isMap() || !entry.has("Type") || !entry.has("Value"))
        {
            LL_WARNS("fsdata") << "Downloaded default for " << name << " is incomplete, ignoring it" << LL_ENDL;
            continue;
        }

        const eControlType type = LLControlGroup::typeStringToEnum(entry["Type"].asString());
        if (type >= TYPE_COUNT)
        {
            LL_WARNS("fsdata") << "Downloaded default for " << name << " has an unknown type, ignoring it" << LL_ENDL;
            continue;
        }

        // LLControlGroup::loadFromFile stops the viewer with an error if the type of an existing setting
        // differs from the one in a defaults file.
        LLControlVariable* existing = group.getControl(name);
        if (existing && !existing->isType(type))
        {
            LL_WARNS("fsdata") << "Downloaded default for " << name << " has the wrong type, ignoring it" << LL_ENDL;
            continue;
        }

        accepted[name] = entry;
    }
    return accepted;
}

bool loadDownloadedDefaults(const std::string& filename, LLControlGroup& group)
{
    LLSD downloaded;
    {
        llifstream file(filename.c_str());
        if (!file.is_open())
        {
            return false;
        }
        if (LLSDSerialize::fromXML(downloaded, file) == LLSDParser::PARSE_FAILURE)
        {
            LL_WARNS("fsdata") << "Downloaded defaults in " << filename << " cannot be read, ignoring them" << LL_ENDL;
            return false;
        }
    }

    const LLSD accepted = filter(downloaded, group);
    if (accepted.size() == 0)
    {
        return false;
    }

    // LLControlGroup only loads from a file. Do not rewrite the downloaded file itself: its modification
    // time is what the next download asks the server to compare against.
    const std::string screened = filename + ".screened";
    {
        llofstream out(screened.c_str());
        if (!out.is_open())
        {
            LL_WARNS("fsdata") << "Cannot write " << screened << ", ignoring downloaded defaults" << LL_ENDL;
            return false;
        }
        LLSDSerialize::toPrettyXML(accepted, out);
    }
    const bool loaded = group.loadFromFile(screened, true) > 0;
    LLFile::remove(screened);
    return loaded;
}
}
