/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */
/*
 * Where CEF keeps its cache (localStorage, cookies, the profile lock).
 *
 * Chromium's process-singleton lock lives in the root cache directory. Two
 * soffice processes that share one directory collide: the second
 * CefInitialize() hands off to the first and fails, leaving its sidebar blank,
 * and the first answers the hand-off like a Chrome relaunch by opening a
 * chrome://newtab window (project#367).
 *
 * Two soffice processes only coexist when they run on different LibreOffice
 * profiles -- a second launch on the same profile is forwarded to the running
 * office by LibreOffice's own pipe before CEF is touched. So the cache is keyed
 * on the profile: the default profile keeps the per-user directory (and the
 * localStorage already in it), and an explicitly chosen profile
 * (-env:UserInstallation=..., as start_all and the eval harness pass) gets a
 * directory inside that profile.
 */

#ifndef INCLUDED_OFFICELABS_CEFCACHEPATH_HXX
#define INCLUDED_OFFICELABS_CEFCACHEPATH_HXX

#include <officelabs/officelabsdllapi.h>

#include <string>
#include <vector>

namespace officelabs {

/// True when the profile was chosen explicitly: a non-empty
/// "-env:UserInstallation=" command-line argument, or a non-empty
/// UserInstallation environment variable (pEnvValue, may be null).
OFFICELABS_DLLPUBLIC bool hasUserInstallationOverride(const std::vector<std::string>& rArgs,
                                                      const char* pEnvValue);

/// The CEF root cache directory: rDefaultRoot when rProfileDir is empty,
/// otherwise rProfileDir/officelabs/cef_data joined with cSep.
OFFICELABS_DLLPUBLIC std::string cefRootCachePath(const std::string& rDefaultRoot,
                                                  const std::string& rProfileDir, char cSep);

/// Where Chromium writes its log: a per-user file inside the folder that "Delete all
/// local data" empties, never a shared one. rBase is $HOME on macOS and %LOCALAPPDATA%
/// on Windows (cSep '\\'); empty in, empty out.
OFFICELABS_DLLPUBLIC std::string cefLogFilePath(const std::string& rBase, char cSep);

/// Starts the browser without the HTTP cache of an earlier run. Nothing uses it: the pages
/// are part of the application, and the local service's answers are not cached. Call it
/// before CefInitialize(), which opens the folder. It renames the folder and returns; the
/// files are deleted on their own thread. Failures are ignored and tried again next time.
///
/// Only "Cache" is removed. "Code Cache" holds compiled scripts, "GPUCache" compiled
/// shaders, and "Local Storage" is the page's own data.
///
/// rProfileDir is empty for the default profile, as in cefRootCachePath(). rUserCaches is
/// the user's cache folder on macOS, where Chromium keeps the cache of our default profile;
/// it is not used for another profile, and empty on Windows.
OFFICELABS_DLLPUBLIC void clearBrowserCache(const std::string& rRootCache,
                                            const std::string& rProfileDir,
                                            const std::string& rUserCaches);

/// Renames rRootCache/Default/Cache to a free old_Cache_<number> beside it, the name
/// Chromium uses for the same purpose. False when there is no such folder, when it or a
/// folder above it up to rRootCache is a link, or when it cannot be renamed.
OFFICELABS_DLLPUBLIC bool setAsideBrowserCache(const std::string& rRootCache) noexcept;

/// The same for rUserCaches/OfficeLabs/cef_data/Default/Cache, which moves to the same place
/// below rRootCache. Nothing else in rUserCaches is touched. False as above, with the
/// folders up to rUserCaches.
OFFICELABS_DLLPUBLIC bool setAsideDefaultProfileCache(const std::string& rUserCaches,
                                                      const std::string& rRootCache) noexcept;

/// Deletes every old_Cache_<number> in rRootCache/Default. Links are neither followed nor
/// removed.
OFFICELABS_DLLPUBLIC void removeSetAsideBrowserCaches(const std::string& rRootCache) noexcept;

} // namespace officelabs

#endif // INCLUDED_OFFICELABS_CEFCACHEPATH_HXX

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
