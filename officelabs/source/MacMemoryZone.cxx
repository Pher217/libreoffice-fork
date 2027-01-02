/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

#include <officelabs/MacMemoryZone.hxx>

#include <sal/log.hxx>

#include <mach/mach.h>
#include <malloc/malloc.h>

#include <atomic>

namespace
{
std::atomic<malloc_zone_t*> g_pSystem = nullptr;

malloc_zone_t* systemZone() { return g_pSystem.load(std::memory_order_acquire); }

size_t zoneSize(malloc_zone_t*, const void* p) { return systemZone()->size(systemZone(), p); }
void* zoneMalloc(malloc_zone_t*, size_t n) { return systemZone()->malloc(systemZone(), n); }
void* zoneCalloc(malloc_zone_t*, size_t nCount, size_t n)
{
    return systemZone()->calloc(systemZone(), nCount, n);
}
void* zoneValloc(malloc_zone_t*, size_t n) { return systemZone()->valloc(systemZone(), n); }
void zoneFree(malloc_zone_t*, void* p) { systemZone()->free(systemZone(), p); }
void* zoneRealloc(malloc_zone_t*, void* p, size_t n)
{
    return systemZone()->realloc(systemZone(), p, n);
}
void zoneDestroy(malloc_zone_t*) {}
void* zoneMemalign(malloc_zone_t*, size_t nAlignment, size_t n)
{
    return systemZone()->memalign(systemZone(), nAlignment, n);
}
void zoneFreeDefiniteSize(malloc_zone_t*, void* p, size_t n)
{
    systemZone()->free_definite_size(systemZone(), p, n);
}

boolean_t zoneClaimedAddress(malloc_zone_t*, void* p)
{
    malloc_zone_t* pSystem = systemZone();
    return pSystem->version < 10 || !pSystem->claimed_address
           || pSystem->claimed_address(pSystem, p);
}

// The system's zone reports, checks and locks its memory itself, so ours has none.
kern_return_t introEnumerate(task_t, void*, unsigned, vm_address_t, memory_reader_t,
                             vm_range_recorder_t)
{
    return KERN_SUCCESS;
}
size_t introGoodSize(malloc_zone_t*, size_t n)
{
    return systemZone()->introspect->good_size(systemZone(), n);
}
boolean_t introCheck(malloc_zone_t*) { return true; }
void introPrint(malloc_zone_t*, boolean_t) {}
void introLog(malloc_zone_t*, void*) {}
void introNothing(malloc_zone_t*) {}
void introStatistics(malloc_zone_t*, malloc_statistics_t* pStatistics) { *pStatistics = {}; }
boolean_t introIsLocked(malloc_zone_t*) { return false; }
}

namespace officelabs
{
void registerSystemMemoryZone()
{
    if (systemZone())
        return;

    // The first zone of the list is the one Chromium takes out and puts back.
    // malloc_default_zone() would be a stand-in that is not in the list.
    vm_address_t* pZones = nullptr;
    unsigned nZones = 0;
    if (malloc_get_all_zones(mach_task_self(), nullptr, &pZones, &nZones) != KERN_SUCCESS
        || nZones == 0)
    {
        SAL_WARN("officelabs.cef", "no memory zones: loading the browser may crash");
        return;
    }
    malloc_zone_t* pSystem = reinterpret_cast<malloc_zone_t*>(pZones[0]);
    // memalign came with version 5, free_definite_size with version 6
    if (pSystem->version < 6 || !pSystem->memalign || !pSystem->free_definite_size)
    {
        SAL_WARN("officelabs.cef", "old memory zone: loading the browser may crash");
        return;
    }
    g_pSystem.store(pSystem, std::memory_order_release);

    static malloc_introspection_t aIntrospection = {};
    aIntrospection.enumerator = introEnumerate;
    aIntrospection.good_size = introGoodSize;
    aIntrospection.check = introCheck;
    aIntrospection.print = introPrint;
    aIntrospection.log = introLog;
    aIntrospection.force_lock = introNothing;
    aIntrospection.force_unlock = introNothing;
    aIntrospection.statistics = introStatistics;
    aIntrospection.zone_locked = introIsLocked;
    aIntrospection.reinit_lock = introNothing;

    static malloc_zone_t aZone = {};
    aZone.size = zoneSize;
    aZone.malloc = zoneMalloc;
    aZone.calloc = zoneCalloc;
    aZone.valloc = zoneValloc;
    aZone.free = zoneFree;
    aZone.realloc = zoneRealloc;
    aZone.destroy = zoneDestroy;
    aZone.zone_name = "OfficeLabsSystemZone";
    aZone.introspect = &aIntrospection;
    aZone.version = 10; // claimed_address came with it
    aZone.memalign = zoneMemalign;
    aZone.free_definite_size = zoneFreeDefiniteSize;
    aZone.claimed_address = zoneClaimedAddress;
    malloc_zone_register(&aZone);
}
}

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
