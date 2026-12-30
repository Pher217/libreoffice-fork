/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */
/*
 * This file is part of the LibreOffice project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 */

#pragma once

#include <rtl/ustring.hxx>

namespace utl
{
/** A text for the user, before its variables are filled in: "%PRODUCTNAME %PRODUCTVERSION" becomes
    the name alone, because the number is LibreOffice's and not the version of OfficeLabs.
    A text with %PRODUCTEXTENSION wants the whole number, as "soffice --version" does. */
inline OUString withoutVersion(const OUString& rText)
{
    if (rText.indexOf("%PRODUCTEXTENSION") != -1)
        return rText;
    return rText.replaceAll("%PRODUCTNAME %PRODUCTVERSION", "%PRODUCTNAME");
}
}

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
