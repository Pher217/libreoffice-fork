/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */
/*
 * Keeps the office's memory reachable while the browser replaces the memory manager.
 *
 * When the browser framework is loaded, Chromium makes its own allocator the
 * default: it registers its zone, takes the system's zone out of the list and puts
 * it back behind its own. A thread that frees memory in between finds no zone for
 * it, and the process ends. Chromium says so itself and asks for a registration
 * before the first thread, but the office loads the browser late, with many threads.
 *
 * So a zone of ours stands in the list first. It owns nothing: it answers for the
 * memory of the system's zone and passes every call on to it.
 */

#ifndef INCLUDED_OFFICELABS_MACMEMORYZONE_HXX
#define INCLUDED_OFFICELABS_MACMEMORYZONE_HXX

#include <officelabs/officelabsdllapi.h>

namespace officelabs {

/// Call on the main thread, before the browser framework is loaded. Later calls
/// do nothing. The zone stays for the life of the process.
OFFICELABS_DLLPUBLIC void registerSystemMemoryZone();

} // namespace officelabs

#endif // INCLUDED_OFFICELABS_MACMEMORYZONE_HXX

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
