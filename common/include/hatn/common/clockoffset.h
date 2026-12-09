/*
    Copyright (c) 2020 - current, Evgeny Sidorov (decfile.com), All rights reserved.

    Distributed under the Boost Software License, Version 1.0. (See accompanying
    file LICENSE or copy at http://www.boost.org/LICENSE_1_0.txt)

*/

/****************************************************************************/
/** @file common/clockoffset.h
  *
  *     Process-wide correction of the OS wall clock.
  *
  *     The corrected UTC time is the OS clock plus an offset. The offset is
  *     measured against a trusted time source (the server) by the application.
  *     DateTime::current*() and DateTime::*SinceEpoch() return the corrected time.
  *     The default offset is 0, so nothing changes until an application sets it.
  *
  */

/****************************************************************************/

#ifndef HATNCLOCKOFFSET_H
#define HATNCLOCKOFFSET_H

#include <cstdint>

#include <hatn/common/common.h>
#include <hatn/common/datetime.h>

HATN_COMMON_NAMESPACE_BEGIN

/**
 * @brief OS wall clock in milliseconds since the epoch, without the offset.
 *
 * Use it to measure the offset. It includes the test skew, see setSimulatedSystemSkewMs().
 */
HATN_COMMON_EXPORT int64_t rawSystemNowMs();

/**
 * @brief Corrected UTC time in milliseconds since the epoch: raw clock plus offset.
 */
HATN_COMMON_EXPORT int64_t correctedNowMs();

/**
 * @brief Current offset to add to the raw clock, in milliseconds.
 */
HATN_COMMON_EXPORT int64_t utcClockOffsetMs();

/**
 * @brief Set the offset measured against a trusted time source.
 *
 * It also re-anchors the steady clock of steadyCorrectedNowMs(). Thread safe.
 */
HATN_COMMON_EXPORT void setUtcClockOffsetMs(int64_t offsetMs);

/**
 * @brief Corrected UTC time that does not follow changes of the OS clock, in milliseconds since the epoch.
 *
 * It is anchored to the corrected time (at the first call, whenever the offset is set and on reanchorSteadyClock())
 * and then advanced by the steady clock. So a user who sets the OS clock does not move it; the next anchoring,
 * which follows a measurement against the server, puts it right. For stamps that must never be moved by the OS
 * clock, such as object ids.
 */
HATN_COMMON_EXPORT int64_t steadyCorrectedNowMs();

/**
 * @brief Anchor the steady clock of steadyCorrectedNowMs() to the corrected time now.
 *
 * Call it when the offset has just been measured, even if it did not change: the steady clock may have lagged (it
 * can stand still while the machine sleeps).
 */
HATN_COMMON_EXPORT void reanchorSteadyClock();

/**
 * @brief Test hook: add a skew to the OS clock as if the user had set a wrong time.
 *
 * Affects rawSystemNowMs() and everything built on it. Use only in tests.
 */
HATN_COMMON_EXPORT void setSimulatedSystemSkewMs(int64_t skewMs);

/**
 * @brief Value that DateTime adds to the OS clock: offset plus test skew.
 */
HATN_COMMON_EXPORT int64_t utcClockShiftMs();

/**
 * @brief Convert a corrected (true) time to the frame of the OS clock.
 *
 * It shows the time as the clock of the device would show it at that moment.
 * Null time is returned as is. The time zone of the argument is kept.
 */
inline DateTime toDeviceFrame(const DateTime& dt)
{
    const auto offset=utcClockOffsetMs();
    if (dt.isNull() || offset==0)
    {
        return dt;
    }
    return DateTime::fromEpochMs(dt.toEpochMs()-offset,dt.timezone());
}

/**
 * @brief Same as toDeviceFrame() for milliseconds since the epoch.
 */
inline int64_t toDeviceFrameMs(int64_t correctedMs)
{
    return correctedMs-utcClockOffsetMs();
}

/**
 * @brief Convert a time in the frame of the OS clock back to corrected (true) time.
 *
 * The inverse of toDeviceFrame(). Use it for a time the user picked or computed from the OS clock (a calendar date,
 * "now plus one hour") before it goes to the core or the server. Null time is returned as is. The time zone of the
 * argument is kept.
 */
inline DateTime fromDeviceFrame(const DateTime& dt)
{
    const auto offset=utcClockOffsetMs();
    if (dt.isNull() || offset==0)
    {
        return dt;
    }
    return DateTime::fromEpochMs(dt.toEpochMs()+offset,dt.timezone());
}

/**
 * @brief Same as fromDeviceFrame() for milliseconds since the epoch.
 */
inline int64_t fromDeviceFrameMs(int64_t deviceMs)
{
    return deviceMs+utcClockOffsetMs();
}

HATN_COMMON_NAMESPACE_END

#endif // HATNCLOCKOFFSET_H
