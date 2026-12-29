#!/usr/bin/env python3
#
# This file is part of the LibreOffice project.
#
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.
#
"""Finds web addresses in a built OfficeLabs that must not reach a customer.

usage: check-built-in-links.py <OfficeLabs.app or instdir>

Links in the menus and dialogs lead to our own pages, and the application must not load lists from
the servers of LibreOffice. What it owes to LibreOffice stays: the credits, the licence texts and
the names of the authors of dictionaries. LibreOffice Help, a menu entry
that says whose help it is, stays as well. Ends with 1 if something is found, 2 if the application
looks incomplete.
"""

import os
import re
import sys

EVERYWHERE = (
    "git.libreoffice.org/core/commit",
    "extensions.libreoffice.org",
    "hub.libreoffice.org/ReleaseNotes",
    "hub.libreoffice.org/donation",
    "hub.libreoffice.org/extensions",
    "hub.libreoffice.org/forum",
    "hub.libreoffice.org/joinus",
    "hub.libreoffice.org/send-feedback",
    "hub.libreoffice.org/volunteersupport",
    "donate.libreoffice.org",
    "www.libreoffice.org/community",
    "www.libreoffice.org/donate",
    "www.libreoffice.org/download",
    "ask.libreoffice.org",
    "www.documentfoundation.org/certification",
    "officelabs.ai",
)
# These also stand in texts that have to stay, so they only count where a link comes from.
IN_FILES = {
    "main.xcd": ("www.libreoffice.org",),
    "aboutdialog.ui": ("libreoffice.org",),
}
# Commands that lead to the community of LibreOffice or to its server; no menu may have them.
COMMANDS = re.compile(rb'[">](\.uno:(?:AdditionsDialog|Donation|GetInvolved|MoreDictionaries|'
                      rb'QuestionAnswers|SendFeedback|WhatsNew))["<]')
# Who has made a dictionary, and the texts of the licences.
KEPT = ("description.xml", "CREDITS.fodt", "LICENSE", "LICENSE.html", "NOTICE")
# Proof that the right files were looked at.
EXPECTED = {
    "main.xcd": ("https://officelabs.tech", "https://docs.officelabs.tech/changelog"),
    "aboutdialog.ui": ("https://officelabs.tech",),
}


def contains(data, address):
    """Texts in the libraries have one or two bytes for each character."""
    return address.encode("ascii") in data or address.encode("utf-16-le") in data


def check(root):
    found, seen = [], set()
    for folder, _, names in os.walk(root):
        for name in names:
            path = os.path.join(folder, name)
            if os.path.islink(path) or name in KEPT:
                continue
            with open(path, "rb") as file:
                data = file.read()
            shown = os.path.relpath(path, root)
            if name.endswith((".ui", ".xml")):
                found += [f"{shown}: {command.decode()}" for command in set(COMMANDS.findall(data))]
            for address in EVERYWHERE + IN_FILES.get(name, ()):
                if contains(data, address):
                    found.append(f"{shown}: {address}")
            if name in EXPECTED:
                seen.add(name)
                found += [f"{shown}: {address} is missing"
                          for address in EXPECTED[name] if not contains(data, address)]
    return sorted(found), sorted(set(EXPECTED) - seen)


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    found, missing = check(sys.argv[1])
    for line in found:
        print(line)
    if missing:
        print("not a complete application, no " + ", ".join(missing), file=sys.stderr)
        return 2
    print(f"{len(found)} places to change" if found else "all links are ours")
    return 1 if found else 0


if __name__ == "__main__":
    sys.exit(main())
