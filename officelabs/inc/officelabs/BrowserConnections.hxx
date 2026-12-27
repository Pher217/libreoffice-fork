/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */
/*
 * Which connections the embedded browser may open.
 *
 * The browser shows our own page, which is part of the application, and that page
 * talks to the local service on 127.0.0.1. It needs nothing else. Chromium brings
 * services of its own that use the network, so there are three layers:
 *
 *   1. browserSwitches() and browserPreferences() turn those services off.
 *   2. isLocalBrowserRequest() is the rule for what a page may load.
 *   3. hostResolverRules() leaves the browser without any other host name, for
 *      whatever 1 and 2 do not cover, also in a later Chromium.
 *
 * No CEF types here, so that the rules can be tested without a browser.
 */

#ifndef INCLUDED_OFFICELABS_BROWSERCONNECTIONS_HXX
#define INCLUDED_OFFICELABS_BROWSERCONNECTIONS_HXX

#include <officelabs/officelabsdllapi.h>
#include <sal/types.h>

#include <string>
#include <string_view>
#include <vector>

namespace officelabs {

/// A command line switch of the browser. Without a value when sValue is empty.
struct BrowserSwitch
{
    std::string sName;
    std::string sValue;
};

/// The switches that turn off Chromium's own network services.
OFFICELABS_DLLPUBLIC std::vector<BrowserSwitch> browserSwitches();

/// Chromium features to turn off, separated by commas, for "disable-features".
/// rExisting is what CEF already has there; it is kept.
OFFICELABS_DLLPUBLIC std::string disabledBrowserFeatures(const std::string& rExisting);

/// A preference of the browser. bOn is its value unless sText is set.
struct BrowserPreference
{
    std::string sName;
    bool bOn;
    std::string sText;
};

/// The preferences that do the same for services without a switch. Those with
/// a name the browser does not know are skipped by the caller.
OFFICELABS_DLLPUBLIC std::vector<BrowserPreference> browserPreferences();

/// For "host-resolver-rules": no host name but 127.0.0.1 leads anywhere.
/// rDevUrl is the address of the development server, normally empty.
OFFICELABS_DLLPUBLIC std::string hostResolverRules(std::string_view aDevUrl);

/// Whether a page's request stays in the browser (data:, blob:) or goes to the
/// local service on 127.0.0.1:nAgentPort. The page's own files are not
/// covered here, see isTrustedUiUrl().
OFFICELABS_DLLPUBLIC bool isLocalBrowserRequest(std::string_view aUrl, sal_uInt16 nAgentPort);

/// The scheme and host of a URL for the log, never a path, query or user name.
OFFICELABS_DLLPUBLIC std::string hostForLog(std::string_view aUrl);

} // namespace officelabs

#endif // INCLUDED_OFFICELABS_BROWSERCONNECTIONS_HXX

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
