/** Screening of the setting defaults downloaded from the Firestorm server. */
#include "linden_common.h"

#include "../fsdefaultsfilter.h"
#include "lltut.h"
#include "namedtempfile.h"
#include "llcontrol.h"
#include "llsdserialize.h"
#include <sstream>

namespace tut
{
    struct defaults_filter_data
    {
        LLControlGroup Global{"FakeGlobal"};

        defaults_filter_data()
        {
            Global.declareBOOL("NoVerifySSLCert", false, "Do not verify SSL peers", LLControlVariable::PERSIST_NO);
            Global.declareBOOL("SomeFeature", false, "A harmless feature switch", LLControlVariable::PERSIST_NO);
            Global.declareS32("SomeLimit", 10, "A harmless number", LLControlVariable::PERSIST_NO);
            Global.declareString("ExternalEditor", "", "Script editor command", LLControlVariable::PERSIST_NO);
        }

        static LLSD entry(const std::string& type, const LLSD& value)
        {
            LLSD result;
            result["Type"]    = type;
            result["Value"]   = value;
            result["Comment"] = "from the server";
            return result;
        }

        static std::string xml(const LLSD& settings)
        {
            std::ostringstream out;
            LLSDSerialize::toXML(settings, out);
            return out.str();
        }
    };
    using defaults_filter_group  = test_group<defaults_filter_data>;
    using defaults_filter_object = defaults_filter_group::object;
    defaults_filter_group defaults_filter_tests("FSDefaultsFilter");

    template<> template<>
    void defaults_filter_object::test<1>()
    {
        set_test_name("security settings that exist in settings.xml are denied");
        for (const char* name : {"NoVerifySSLCert", "BrowserIgnoreSSLCertErrors", "CertStore", "Socks5ProxyEnabled",
                                 "Socks5ProxyHost", "BrowserProxyAddress", "HttpProxyType", "ExternalEditor",
                                 "LeapCommand", "LeapPlaybackEventsCommand", "GridListDownload", "GridListDownloadURL",
                                 "CurrentGrid", "CmdLineGridChoice", "CmdLineLoginURI", "CmdLineHelperURI", "LoginPage",
                                 "ForceLoginURL", "AutoLogin", "UserLoginInfo", "RememberPassword", "SettingsBackupPath",
                                 "FSdataQAtest", "CrashHostUrl", "VoiceHost", "VivoxVoiceHost", "MapServerURL",
                                 "BrowserWebSecurityDisabled", "ExternalWebsocketSyncEnable", "DiskCacheDirName",
                                 "VivoxLogDirectory", "VoiceLogFile", "FSSoundCacheLocation", "AutoQueryGridStatusURL"})
        {
            ensure(std::string(name) + " is denied", FSDefaultsFilter::isDenied(name));
        }
        ensure("matching ignores case", FSDefaultsFilter::isDenied("noverifysslcert"));
    }

    template<> template<>
    void defaults_filter_object::test<2>()
    {
        set_test_name("ordinary settings are not denied");
        for (const char* name : {"RenderMaxPartCount", "AvatarPhysics", "FSShowInboxFolder", "MuteSounds", "ChatFontSize"})
        {
            ensure(std::string(name) + " is allowed", !FSDefaultsFilter::isDenied(name));
        }
    }

    template<> template<>
    void defaults_filter_object::test<3>()
    {
        set_test_name("filter keeps good entries and drops denied, malformed and mistyped ones");
        LLSD downloaded;
        downloaded["SomeFeature"]     = entry("Boolean", true);
        downloaded["SomeLimit"]       = entry("String", "x"); // the existing setting is a number
        downloaded["NoVerifySSLCert"] = entry("Boolean", true);
        downloaded["ExternalEditor"]  = entry("String", "evil.exe");
        downloaded["WrongType"]       = entry("Nonsense", 1);
        downloaded["NoValue"]["Type"] = "Boolean";
        downloaded["NotAMap"]         = "text";
        downloaded["SomeLimit2"]      = entry("Boolean", true);

        const LLSD accepted = FSDefaultsFilter::filter(downloaded, Global);
        ensure("good boolean kept", accepted.has("SomeFeature"));
        ensure("new setting of a valid type kept", accepted.has("SomeLimit2"));
        ensure("wrong type for an existing setting dropped", !accepted.has("SomeLimit"));
        ensure("denied setting dropped", !accepted.has("NoVerifySSLCert"));
        ensure("denied setting dropped (editor)", !accepted.has("ExternalEditor"));
        ensure("unknown type dropped", !accepted.has("WrongType"));
        ensure("entry without a value dropped", !accepted.has("NoValue"));
        ensure("entry that is not a map dropped", !accepted.has("NotAMap"));
    }

    template<> template<>
    void defaults_filter_object::test<4>()
    {
        set_test_name("a downloaded file applies allowed defaults and ignores the rest");
        LLSD downloaded;
        downloaded["SomeFeature"]     = entry("Boolean", true);
        downloaded["SomeLimit"]       = entry("S32", 20);
        downloaded["NoVerifySSLCert"] = entry("Boolean", true);
        downloaded["ExternalEditor"]  = entry("String", "evil.exe");
        NamedTempFile file("fs_defaults", xml(downloaded));

        ensure("something applied", FSDefaultsFilter::loadDownloadedDefaults(file.getPath().string(), Global));
        ensure_equals("allowed boolean default changed", Global.getBOOL("SomeFeature"), true);
        ensure_equals("allowed number default changed", Global.getS32("SomeLimit"), 20);
        ensure_equals("certificate verification stays on", Global.getBOOL("NoVerifySSLCert"), false);
        ensure_equals("editor command stays empty", Global.getString("ExternalEditor"), "");
        ensure("no leftover screened file", !LLFile::isfile(file.getPath().string() + ".screened"));
    }

    template<> template<>
    void defaults_filter_object::test<5>()
    {
        set_test_name("a file with a mistyped setting no longer stops the viewer");
        LLSD downloaded;
        downloaded["SomeLimit"]   = entry("String", "not a number");
        downloaded["SomeFeature"] = entry("Boolean", true);
        NamedTempFile file("fs_defaults", xml(downloaded));

        ensure("rest of the file still applied", FSDefaultsFilter::loadDownloadedDefaults(file.getPath().string(), Global));
        ensure_equals("mistyped setting unchanged", Global.getS32("SomeLimit"), 10);
        ensure_equals("good setting applied", Global.getBOOL("SomeFeature"), true);
    }

    template<> template<>
    void defaults_filter_object::test<6>()
    {
        set_test_name("missing, malformed and empty files are ignored");
        ensure("missing file", !FSDefaultsFilter::loadDownloadedDefaults("this_file_does_not_exist.xml", Global));
        NamedTempFile malformed("fs_defaults_bad", "<llsd><map><key>broken");
        ensure("malformed file", !FSDefaultsFilter::loadDownloadedDefaults(malformed.getPath().string(), Global));
        NamedTempFile empty("fs_defaults_empty", xml(LLSD::emptyMap()));
        ensure("empty file", !FSDefaultsFilter::loadDownloadedDefaults(empty.getPath().string(), Global));
        NamedTempFile only_denied("fs_defaults_denied", xml([] { LLSD s; s["NoVerifySSLCert"] = defaults_filter_data::entry("Boolean", true); return s; }()));
        ensure("file with only denied settings", !FSDefaultsFilter::loadDownloadedDefaults(only_denied.getPath().string(), Global));
        ensure_equals("nothing changed", Global.getBOOL("NoVerifySSLCert"), false);
    }
}
