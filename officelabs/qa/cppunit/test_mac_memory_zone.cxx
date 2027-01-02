/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */
/* The browser takes the system's memory zone out of the list for a moment. */

#include <officelabs/MacMemoryZone.hxx>

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>

#include <mach/mach.h>
#include <malloc/malloc.h>

#include <cstdlib>

namespace
{
malloc_zone_t* firstZone()
{
    vm_address_t* pZones = nullptr;
    unsigned nZones = 0;
    malloc_get_all_zones(mach_task_self(), nullptr, &pZones, &nZones);
    return reinterpret_cast<malloc_zone_t*>(pZones[0]);
}

unsigned zoneCount()
{
    vm_address_t* pZones = nullptr;
    unsigned nZones = 0;
    malloc_get_all_zones(mach_task_self(), nullptr, &pZones, &nZones);
    return nZones;
}

class MacMemoryZoneTest : public CppUnit::TestFixture
{
public:
    // GIVEN memory of the office WHEN the system's zone is out of the list, as while
    // the browser is loaded, THEN the memory still has a zone that can free it.
    void testMemoryHasAZoneWhileTheSystemZoneIsOut()
    {
        malloc_zone_t* pSystem = firstZone();
        officelabs::registerSystemMemoryZone();
        void* p = std::malloc(100);

        malloc_zone_unregister(pSystem);
        const bool bFound = malloc_zone_from_ptr(p) != nullptr;
        malloc_zone_register(pSystem);

        std::free(p);
        CPPUNIT_ASSERT(bFound);
    }

    // GIVEN the zone is registered WHEN it is asked for again THEN there is no second one.
    void testSecondCallAddsNothing()
    {
        officelabs::registerSystemMemoryZone();
        const unsigned nBefore = zoneCount();
        officelabs::registerSystemMemoryZone();
        CPPUNIT_ASSERT_EQUAL(nBefore, zoneCount());
    }

    CPPUNIT_TEST_SUITE(MacMemoryZoneTest);
    CPPUNIT_TEST(testMemoryHasAZoneWhileTheSystemZoneIsOut);
    CPPUNIT_TEST(testSecondCallAddsNothing);
    CPPUNIT_TEST_SUITE_END();
};

CPPUNIT_TEST_SUITE_REGISTRATION(MacMemoryZoneTest);
}

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
