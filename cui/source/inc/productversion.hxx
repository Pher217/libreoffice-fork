/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */
/*
 * This file is part of the LibreOffice project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 */

#pragma once

#include <algorithm>
#include <sstream>
#include <string>

#include <boost/property_tree/json_parser.hpp>

#include <rtl/character.hxx>
#include <rtl/string.hxx>
#include <rtl/ustring.hxx>

/** The version of OfficeLabs from the officelabs-source.json that a release build puts beside the
    sidebar. Empty for a build without one and for anything that is no version. */
inline OUString productVersionFromStamp(const OString& rJson)
{
    std::string sVersion;
    try
    {
        std::istringstream aStream{ std::string(rJson) };
        boost::property_tree::ptree aTree;
        boost::property_tree::read_json(aStream, aTree);
        sVersion = aTree.get<std::string>("product_version", "");
    }
    catch (const boost::property_tree::ptree_error&)
    {
    }

    const auto isPart = [](unsigned char c) {
        return rtl::isAsciiAlphanumeric(c) || c == '.' || c == '-' || c == '+';
    };
    if (sVersion.empty() || sVersion.size() > 32
        || !rtl::isAsciiDigit(static_cast<unsigned char>(sVersion[0]))
        || !std::all_of(sVersion.begin(), sVersion.end(), isPart))
        return OUString();
    return OUString::createFromAscii(sVersion);
}

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
