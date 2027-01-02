/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */
/* The browser takes the system's memory zone out of the list for a moment. */

#include <officelabs/MacMemoryZone.hxx>

#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>

#include <mach/mach.h>
#include <malloc/malloc.h>

#include <algorithm>
#include <cstdlib>
#include <vector>

namespace
{
std::vector<malloc_zone_t*> zones()
{
    vm_address_t* pZones = nullptr;
    unsigned nZones = 0;
    malloc_get_all_zones(mach_task_self(), nullptr, &pZones, &nZones);
    auto p = reinterpret_cast<malloc_zone_t**>(pZones);
    return { p, p + nZones };
}

class MacMemoryZoneTest : public CppUnit::TestFixture
{
public:
    // GIVEN memory of the office WHEN the system's zone, the first one, is left out,
    // as while the browser is loaded, THEN another zone still answers for it.
    void testMemoryHasAZoneWithoutTheSystemZone()
    {
        officelabs::registerSystemMemoryZone();
        void* p = std::malloc(100);
        const auto aZones = zones();
        const bool bFound = std::any_of(aZones.begin() + 1, aZones.end(), [p](malloc_zone_t* pZone) {
            return pZone->size(pZone, p) > 0;
        });
        std::free(p);
        CPPUNIT_ASSERT(bFound);
    }

    // GIVEN the zone is registered WHEN it is asked for again THEN there is no second one.
    void testSecondCallAddsNothing()
    {
        officelabs::registerSystemMemoryZone();
        const size_t nBefore = zones().size();
        officelabs::registerSystemMemoryZone();
        CPPUNIT_ASSERT_EQUAL(nBefore, zones().size());
    }

    CPPUNIT_TEST_SUITE(MacMemoryZoneTest);
    CPPUNIT_TEST(testMemoryHasAZoneWithoutTheSystemZone);
    CPPUNIT_TEST(testSecondCallAddsNothing);
    CPPUNIT_TEST_SUITE_END();
};

CPPUNIT_TEST_SUITE_REGISTRATION(MacMemoryZoneTest);
}

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
