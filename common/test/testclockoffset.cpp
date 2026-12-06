#include <boost/test/unit_test.hpp>

#include <cstdlib>

#include <hatn/common/datetime.h>
#include <hatn/common/clockoffset.h>

HATN_USING
HATN_COMMON_USING

namespace {

// restores the process-wide clock state whatever happens in the test
struct ClockGuard
{
    ClockGuard()
    {
        setSimulatedSystemSkewMs(0);
        setUtcClockOffsetMs(0);
    }

    ~ClockGuard()
    {
        setSimulatedSystemSkewMs(0);
        setUtcClockOffsetMs(0);
    }
};

int64_t absDiff(int64_t a, int64_t b)
{
    return std::llabs(a-b);
}

constexpr int64_t Tolerance=2000;
constexpr int64_t Hour=3600*1000;

}

BOOST_AUTO_TEST_SUITE(TestClockOffset)

BOOST_AUTO_TEST_CASE(TestDefaultIsRawClock)
{
    ClockGuard guard;

    BOOST_CHECK_EQUAL(utcClockOffsetMs(),0);
    BOOST_CHECK_EQUAL(utcClockShiftMs(),0);
    BOOST_CHECK_LT(absDiff(correctedNowMs(),rawSystemNowMs()),Tolerance);
    BOOST_CHECK_LT(absDiff(DateTime::millisecondsSinceEpoch(),rawSystemNowMs()),Tolerance);
}

BOOST_AUTO_TEST_CASE(TestOffsetShiftsCurrentTime)
{
    ClockGuard guard;

    const auto raw=rawSystemNowMs();
    setUtcClockOffsetMs(-Hour);

    BOOST_CHECK_EQUAL(utcClockOffsetMs(),-Hour);
    BOOST_CHECK_LT(absDiff(rawSystemNowMs(),raw),Tolerance);
    BOOST_CHECK_LT(absDiff(correctedNowMs(),raw-Hour),Tolerance);
    BOOST_CHECK_LT(absDiff(DateTime::millisecondsSinceEpoch(),raw-Hour),Tolerance);
    BOOST_CHECK_LT(absDiff(static_cast<int64_t>(DateTime::secondsSinceEpoch())*1000,raw-Hour),Tolerance+1000);
    BOOST_CHECK_LT(absDiff(DateTime::currentUtc().toEpochMs(),raw-Hour),Tolerance);
    BOOST_CHECK_LT(absDiff(DateTime::currentLocal().toEpochMs(),raw-Hour),Tolerance);

    DateTime loaded;
    loaded.loadCurrentUtc();
    BOOST_CHECK_LT(absDiff(loaded.toEpochMs(),raw-Hour),Tolerance);
    loaded.loadCurrentLocal();
    BOOST_CHECK_LT(absDiff(loaded.toEpochMs(),raw-Hour),Tolerance);
}

BOOST_AUTO_TEST_CASE(TestDateAndTimeFollowOffset)
{
    ClockGuard guard;

    // a shift of 48 hours moves the current date by two days whatever the time of day is
    const auto before=Date::currentUtc();
    setUtcClockOffsetMs(48*Hour);
    const auto after=Date::currentUtc();
    BOOST_CHECK(before.toNumber()!=after.toNumber());

    const auto expected=DateTime::fromEpochMs(rawSystemNowMs()+48*Hour).date();
    BOOST_CHECK(after.toNumber()==expected.toNumber()
                || after.toNumber()==DateTime::fromEpochMs(rawSystemNowMs()+48*Hour-Tolerance).date().toNumber());

    // the time of day moves by the offset modulo a day
    setUtcClockOffsetMs(Hour);
    const auto hourBefore=static_cast<int>((rawSystemNowMs()/Hour)%24);
    const auto t=Time::currentUtc();
    const auto hourAfter=static_cast<int>((rawSystemNowMs()/Hour)%24);
    // the raw hour may change between the reads, so accept the shifted hour of either read
    BOOST_CHECK(t.hour()==(hourBefore+1)%24 || t.hour()==(hourAfter+1)%24);
}

BOOST_AUTO_TEST_CASE(TestSimulatedSkewIsCorrectedByOffset)
{
    ClockGuard guard;

    const auto real=rawSystemNowMs();

    // the device clock is 15 minutes fast
    setSimulatedSystemSkewMs(15*60*1000);
    BOOST_CHECK_LT(absDiff(DateTime::millisecondsSinceEpoch(),real+15*60*1000),Tolerance);

    // the offset measured against the server brings the time back
    setUtcClockOffsetMs(-15*60*1000);
    BOOST_CHECK_LT(absDiff(DateTime::millisecondsSinceEpoch(),real),Tolerance);
    BOOST_CHECK_LT(absDiff(DateTime::currentUtc().toEpochMs(),real),Tolerance);
    BOOST_CHECK_LT(absDiff(correctedNowMs(),real),Tolerance);
}

BOOST_AUTO_TEST_CASE(TestDeviceFrame)
{
    ClockGuard guard;

    // the device clock is one hour slow, the offset is +1 hour
    setSimulatedSystemSkewMs(-Hour);
    setUtcClockOffsetMs(Hour);

    const auto trueTime=DateTime::currentUtc();
    const auto shown=toDeviceFrame(trueTime);
    BOOST_CHECK_EQUAL(trueTime.toEpochMs()-shown.toEpochMs(),Hour);
    BOOST_CHECK_EQUAL(toDeviceFrameMs(trueTime.toEpochMs()),shown.toEpochMs());

    // a true "now" looks like "now" on the clock of the device
    BOOST_CHECK_LT(absDiff(shown.toEpochMs(),rawSystemNowMs()),Tolerance);

    // the time zone is kept, null stays null
    const auto zoned=DateTime::fromEpochMs(trueTime.toEpochMs(),60);
    BOOST_CHECK_EQUAL(toDeviceFrame(zoned).timezone(),60);
    BOOST_CHECK(toDeviceFrame(DateTime{}).isNull());

    // no offset, no change
    setUtcClockOffsetMs(0);
    BOOST_CHECK_EQUAL(toDeviceFrame(trueTime).toEpochMs(),trueTime.toEpochMs());
}

// Stage 5, written without being compiled.
BOOST_AUTO_TEST_CASE(TestDeviceFrameRoundTrip)
{
    ClockGuard guard;

    setUtcClockOffsetMs(-20*60*1000);

    const auto trueTime=DateTime::fromEpochMs(1700000000123,120);
    const auto shown=toDeviceFrame(trueTime);
    BOOST_CHECK_EQUAL(shown.toEpochMs()-trueTime.toEpochMs(),20*60*1000);
    const auto back=fromDeviceFrame(shown);
    BOOST_CHECK_EQUAL(back.toEpochMs(),trueTime.toEpochMs());
    BOOST_CHECK_EQUAL(back.timezone(),120);

    BOOST_CHECK_EQUAL(fromDeviceFrameMs(toDeviceFrameMs(1700000000123)),1700000000123);
    BOOST_CHECK_EQUAL(fromDeviceFrameMs(1700000000000),1700000000000-20*60*1000);

    // null stays null; no offset, no change
    BOOST_CHECK(fromDeviceFrame(DateTime{}).isNull());
    setUtcClockOffsetMs(0);
    BOOST_CHECK_EQUAL(fromDeviceFrame(trueTime).toEpochMs(),trueTime.toEpochMs());
    BOOST_CHECK_EQUAL(fromDeviceFrameMs(5),5);
}

BOOST_AUTO_TEST_CASE(TestSteadyClockIgnoresTheOsClock)
{
    ClockGuard guard;

    // anchored at the corrected time, it follows the corrected clock
    BOOST_CHECK_LT(absDiff(steadyCorrectedNowMs(),correctedNowMs()),Tolerance);

    // the user sets the OS clock 10 minutes ahead: the corrected clock follows it, the steady one does not
    const auto real=rawSystemNowMs();
    setSimulatedSystemSkewMs(10*60*1000);
    BOOST_CHECK_LT(absDiff(correctedNowMs(),real+10*60*1000),Tolerance);
    BOOST_CHECK_LT(absDiff(steadyCorrectedNowMs(),real),Tolerance);

    // anchoring anew puts it on the corrected clock
    reanchorSteadyClock();
    BOOST_CHECK_LT(absDiff(steadyCorrectedNowMs(),correctedNowMs()),Tolerance);
}

BOOST_AUTO_TEST_CASE(TestSettingTheOffsetAnchorsTheSteadyClock)
{
    ClockGuard guard;

    // the device clock is 15 minutes fast; ids made so far are in its frame
    const auto real=rawSystemNowMs();
    setSimulatedSystemSkewMs(15*60*1000);
    reanchorSteadyClock();
    BOOST_CHECK_LT(absDiff(steadyCorrectedNowMs(),real+15*60*1000),Tolerance);

    // the measured offset brings the steady clock to the real time at once
    setUtcClockOffsetMs(-15*60*1000);
    BOOST_CHECK_LT(absDiff(steadyCorrectedNowMs(),real),Tolerance);
    BOOST_CHECK_LT(absDiff(steadyCorrectedNowMs(),correctedNowMs()),Tolerance);
}

BOOST_AUTO_TEST_SUITE_END()
