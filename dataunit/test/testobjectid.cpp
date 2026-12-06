#include <tuple>
#include <vector>

#include <boost/test/unit_test.hpp>

#include <hatn/common/clockoffset.h>
#include <hatn/dataunit/objectid.h>

HATN_USING
HATN_COMMON_USING
HATN_DATAUNIT_USING

namespace {

auto order(const ObjectId& id)
{
    return std::make_tuple(id.timepoint(),id.seq());
}

struct ClockGuard
{
    ClockGuard()
    {
        setUtcClockOffsetMs(0);
    }

    ~ClockGuard()
    {
        setUtcClockOffsetMs(0);
    }
};

}

BOOST_AUTO_TEST_SUITE(TestObjectId)

// One case on purpose: the generator keeps the last id of the process, so the steps depend on each other.
BOOST_AUTO_TEST_CASE(TestClockCorrection)
{
    ClockGuard guard;

    // ids follow the order of creation
    std::vector<ObjectId> ids;
    for (size_t i=0;i<1000;i++)
    {
        ids.push_back(ObjectId::generateId());
    }
    for (size_t i=1;i<ids.size();i++)
    {
        BOOST_REQUIRE(order(ids[i])>order(ids[i-1]));
    }

    // a correction forward moves the time of new ids by the same amount
    auto before=ObjectId::generateId();
    setUtcClockOffsetMs(5000);
    auto afterForward=ObjectId::generateId();
    // setting the offset anchors the clock anew: the OS and steady clocks may differ by a few milliseconds
    BOOST_CHECK_GE(afterForward.timepoint(),before.timepoint()+5000-50);
    BOOST_CHECK_LT(afterForward.timepoint(),before.timepoint()+5000+2000);

    // a correction backward never reorders ids: they stay at the last time and the sequence grows
    setUtcClockOffsetMs(-20000);
    std::vector<ObjectId> afterBackward;
    for (size_t i=0;i<100;i++)
    {
        afterBackward.push_back(ObjectId::generateId());
    }
    BOOST_CHECK(order(afterBackward.front())>order(afterForward));
    BOOST_CHECK_GE(afterBackward.front().timepoint(),afterForward.timepoint());
    for (size_t i=1;i<afterBackward.size();i++)
    {
        BOOST_REQUIRE(order(afterBackward[i])>order(afterBackward[i-1]));
    }

    // ids are distinct strings even when the time does not move
    BOOST_CHECK(afterBackward[0].toString()!=afterBackward[1].toString());
}

BOOST_AUTO_TEST_SUITE_END()
