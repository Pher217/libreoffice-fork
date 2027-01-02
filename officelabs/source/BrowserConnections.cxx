/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

#include <officelabs/BrowserConnections.hxx>

#include <algorithm>

namespace officelabs {

namespace {

bool startsWith(std::string_view aText, std::string_view aStart)
{
    return aText.substr(0, aStart.size()) == aStart;
}

/// "host:port" of scheme://user@host:port/path, empty without "://".
std::string_view authorityOf(std::string_view aUrl)
{
    const size_t nScheme = aUrl.find("://");
    if (nScheme == std::string_view::npos)
        return {};
    std::string_view aRest = aUrl.substr(nScheme + 3);
    aRest = aRest.substr(0, aRest.find_first_of("/?#\\"));
    const size_t nUser = aRest.rfind('@');
    return nUser == std::string_view::npos ? aRest : aRest.substr(nUser + 1);
}

} // anonymous namespace

std::vector<BrowserSwitch> browserSwitches()
{
    // Two services have no switch: every normal profile registers for push messages
    // (UserCloudPolicyInvalidatorFactory in Chromium 144) and asks once a day for the
    // signed-in accounts (AccountInvestigator). Their addresses can be replaced.
    // Chromium itself refuses port 9, so no connection is made.
    //
    // A third one, the RLZ usage ping, has neither. hostResolverRules() stops it.
    const std::string sNowhere = "https://127.0.0.1:9/";
    return {
        { "gaia-url", sNowhere },
        { "gcm-checkin-url", sNowhere },
        { "gcm-mcs-endpoint", sNowhere },
        { "gcm-registration-url", sNowhere },
        { "allow-browser-signin", "false" },
        { "disable-background-networking", "" },
        { "disable-breakpad", "" },
        { "disable-component-update", "" },
        { "disable-default-apps", "" },
        { "disable-domain-reliability", "" },
        { "disable-extensions", "" },
        { "disable-field-trial-config", "" },
        { "disable-sync", "" },
        { "no-pings", "" },
        // The page needs no proxy, and a proxy would resolve names for the browser,
        // past hostResolverRules().
        { "no-proxy-server", "" },
    };
}

std::string disabledBrowserFeatures(const std::string& rExisting)
{
    std::string sFeatures = rExisting;
    // MacAppCodeSignClone is no network service. At every start it copies the application
    // to a temporary folder, with soffice as a hard link, and deletes the copy after quitting.
    // macOS can then start the office under the name in that copy, and it fails at once.
    for (const char* pFeature :
         { "AimEnabled", "AimServerEligibilityEnabled", "AimServerRequestOnStartupEnabled",
           "AutofillServerCommunication", "MacAppCodeSignClone", "MediaRouter",
           "NetworkTimeServiceQuerying", "OptimizationGuideOnDeviceModel", "OptimizationHints",
           "Translate" })
    {
        if (!sFeatures.empty())
            sFeatures += ',';
        sFeatures += pFeature;
    }
    return sFeatures;
}

std::vector<BrowserPreference> browserPreferences()
{
    return {
        { "autofill.credit_card_enabled", false, "" },
        { "autofill.profile_enabled", false, "" },
        { "dns_over_https.mode", false, "off" },
        { "network_time.network_time_queries_enabled", false, "" },
        { "safebrowsing.enabled", false, "" },
        { "search.suggest_enabled", false, "" },
        { "signin.allowed", false, "" },
        { "translate.enabled", false, "" },
    };
}

std::string hostResolverRules(std::string_view aDevUrl)
{
    std::string sRules = "MAP * ~NOTFOUND , EXCLUDE 127.0.0.1";
    const std::string_view aHost = authorityOf(aDevUrl);
    if (!aHost.empty())
        sRules += " , EXCLUDE " + std::string(aHost.substr(0, aHost.rfind(':')));
    return sRules;
}

bool isLocalBrowserRequest(std::string_view aUrl, sal_uInt16 nAgentPort)
{
    if (startsWith(aUrl, "data:") || startsWith(aUrl, "blob:"))
        return true;
    const std::string sService = "http://127.0.0.1:" + std::to_string(nAgentPort);
    if (!startsWith(aUrl, sService))
        return false;
    // Not "8766" as the start of another port, nor as a user name before '@'.
    const std::string_view aRest = aUrl.substr(sService.size());
    return aRest.empty() || aRest[0] == '/' || aRest[0] == '?' || aRest[0] == '#';
}

std::string hostForLog(std::string_view aUrl)
{
    const std::string_view aScheme = aUrl.substr(0, aUrl.find(':'));
    const std::string_view aHost = authorityOf(aUrl);
    std::string sResult(aScheme.substr(0, 20));
    if (!aHost.empty())
        sResult.append("://").append(aHost.substr(0, 253));
    // It goes into a text file, one line each.
    std::replace_if(sResult.begin(), sResult.end(),
                    [](unsigned char c) { return c < 0x21 || c > 0x7E; }, '?');
    return sResult;
}

} // namespace officelabs

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
