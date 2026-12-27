/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */
/*
 * This file is part of the LibreOffice project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 */

#include <officelabs/CefCachePath.hxx>

#include <sal/log.hxx>

#include <exception>
#include <filesystem>
#include <initializer_list>
#include <system_error>
#include <thread>

namespace {

namespace fs = std::filesystem;

const char aSetAsidePrefix[] = "old_Cache_";

/// A folder itself, not a link or a Windows junction to one.
bool isFolder(const fs::path& rPath)
{
    std::error_code aError;
    return fs::symlink_status(rPath, aError).type() == fs::file_type::directory;
}

/// The folder rNames below rBase, or an empty path when it, rBase or one between is missing
/// or a link.
fs::path folderBelow(const std::string& rBase, std::initializer_list<const char*> aNames)
{
    fs::path aPath(std::u8string(rBase.begin(), rBase.end()));
    bool bFolders = isFolder(aPath);
    for (const char* pName : aNames)
    {
        aPath /= pName;
        bFolders = bFolders && isFolder(aPath);
    }
    return bFolders ? aPath : fs::path();
}

/// Moves rCache into rProfile, under a name removeSetAsideBrowserCaches() looks for.
bool setAside(const fs::path& rCache, const fs::path& rProfile)
{
    if (rCache.empty() || rProfile.empty())
        return false;
    for (int i = 0; i < 100; ++i)
    {
        const fs::path aOld = rProfile / (aSetAsidePrefix + std::to_string(i));
        if (fs::exists(fs::symlink_status(aOld)))
            continue;
        fs::rename(rCache, aOld);
        return true;
    }
    return false;
}

} // anonymous namespace

namespace officelabs {

bool hasUserInstallationOverride(const std::vector<std::string>& rArgs, const char* pEnvValue)
{
    static const std::string aPrefix = "-env:UserInstallation=";
    for (const std::string& rArg : rArgs)
    {
        if (rArg.size() > aPrefix.size() && rArg.compare(0, aPrefix.size(), aPrefix) == 0)
            return true;
    }
    return pEnvValue && *pEnvValue;
}

std::string cefRootCachePath(const std::string& rDefaultRoot, const std::string& rProfileDir,
                             char cSep)
{
    if (rProfileDir.empty())
        return rDefaultRoot;

    std::string aRoot = rProfileDir;
    if (aRoot.back() != cSep)
        aRoot += cSep;
    return aRoot + "officelabs" + cSep + "cef_data";
}

std::string cefLogFilePath(const std::string& rBase, char cSep)
{
    if (rBase.empty())
        return {};
    return cSep == '\\' ? rBase + "\\OfficeLabs\\logs\\cef.log"
                        : rBase + "/Library/Logs/OfficeLabs/cef.log";
}

bool setAsideBrowserCache(const std::string& rRootCache) noexcept
{
    try
    {
        return setAside(folderBelow(rRootCache, { "Default", "Cache" }),
                        folderBelow(rRootCache, { "Default" }));
    }
    catch (const std::exception& e)
    {
        SAL_WARN("officelabs.cef", "Old browser cache kept: " << e.what());
        return false;
    }
}

bool setAsideDefaultProfileCache(const std::string& rUserCaches,
                                 const std::string& rRootCache) noexcept
{
    try
    {
        return setAside(folderBelow(rUserCaches, { "OfficeLabs", "cef_data", "Default", "Cache" }),
                        folderBelow(rRootCache, { "Default" }));
    }
    catch (const std::exception& e)
    {
        SAL_WARN("officelabs.cef", "Old browser cache kept: " << e.what());
        return false;
    }
}

void removeSetAsideBrowserCaches(const std::string& rRootCache) noexcept
{
    try
    {
        const fs::path aProfile = folderBelow(rRootCache, { "Default" });
        if (aProfile.empty())
            return;
        const fs::path aPrefix(aSetAsidePrefix);
        std::vector<fs::path> aFolders;
        for (const fs::directory_entry& rEntry : fs::directory_iterator(aProfile))
        {
            if (rEntry.path().filename().native().starts_with(aPrefix.native())
                && isFolder(rEntry.path()))
                aFolders.push_back(rEntry.path());
        }
        for (const fs::path& rFolder : aFolders)
        {
            std::error_code aError;
            fs::remove_all(rFolder, aError);
            SAL_WARN_IF(aError, "officelabs.cef", "Old browser cache kept: " << aError.message());
        }
    }
    catch (const std::exception& e)
    {
        SAL_WARN("officelabs.cef", "Old browser cache kept: " << e.what());
    }
}

void clearBrowserCache(const std::string& rRootCache, const std::string& rProfileDir,
                       const std::string& rUserCaches)
{
    setAsideBrowserCache(rRootCache);
    if (rProfileDir.empty())
        setAsideDefaultProfileCache(rUserCaches, rRootCache);
    try
    {
        std::thread([rRootCache] { removeSetAsideBrowserCaches(rRootCache); }).detach();
    }
    catch (const std::exception& e)
    {
        SAL_WARN("officelabs.cef", "Old browser cache kept: " << e.what());
    }
}

} // namespace officelabs

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
