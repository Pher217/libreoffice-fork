/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */
/*
 * Empties what the pages of the embedded browser have stored.
 *
 * Chromium keeps Local Storage in a database that only marks a removed entry; the old
 * value stays in its files until they happen to be rewritten. Clearing all origins at once
 * is what makes Chromium rewrite them (StoragePartition::ClearData, perform_storage_cleanup).
 * Session Storage is emptied and rewritten with it.
 */

#ifndef INCLUDED_OFFICELABS_BROWSERSTORAGE_HXX
#define INCLUDED_OFFICELABS_BROWSERSTORAGE_HXX

#ifdef HAVE_FEATURE_CEF

#include <include/cef_browser.h>

#include <functional>

namespace officelabs {

/// Empties the Local and Session Storage of every page and rewrites the files. Every open page
/// gets a "storage" event without a key, and may store again what it still needs.
///
/// Call it on the browser's UI thread. fnDone is called there exactly once: true when the files
/// are rewritten, false when Chromium refused or the page went away.
void clearBrowserStorage(const CefRefPtr<CefBrowser>& rBrowser, std::function<void(bool)> fnDone);

} // namespace officelabs

#endif // HAVE_FEATURE_CEF
#endif // INCLUDED_OFFICELABS_BROWSERSTORAGE_HXX

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
