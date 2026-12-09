/*
    Copyright (c) 2020 - current, Evgeny Sidorov (decfile.com), All rights reserved.

    Distributed under the Boost Software License, Version 1.0. (See accompanying
    file LICENSE or copy at http://www.boost.org/LICENSE_1_0.txt)

*/

/****************************************************************************/
/** @file common/clockoffset.cpp
  *
  *     Process-wide correction of the OS wall clock.
  *
  */

#include <atomic>
#include <chrono>
#include <mutex>

#include <hatn/common/clockoffset.h>

HATN_COMMON_NAMESPACE_BEGIN

namespace {

std::atomic<int64_t> g_offsetMs{0};
std::atomic<int64_t> g_simulatedSkewMs{0};

// the steady clock of steadyCorrectedNowMs(): the corrected time at the moment of anchoring and the steady time then
std::mutex g_anchorMutex;
bool g_anchored=false;
int64_t g_anchorCorrectedMs=0;
int64_t g_anchorSteadyMs=0;

int64_t steadyNowMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// call under g_anchorMutex
void anchorLocked()
{
    g_anchorCorrectedMs=correctedNowMs();
    g_anchorSteadyMs=steadyNowMs();
    g_anchored=true;
}

}

//---------------------------------------------------------------

int64_t rawSystemNowMs()
{
    auto ms=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    return static_cast<int64_t>(ms)+g_simulatedSkewMs.load(std::memory_order_relaxed);
}

//---------------------------------------------------------------

int64_t correctedNowMs()
{
    return rawSystemNowMs()+g_offsetMs.load(std::memory_order_relaxed);
}

//---------------------------------------------------------------

int64_t utcClockOffsetMs()
{
    return g_offsetMs.load(std::memory_order_relaxed);
}

//---------------------------------------------------------------

void setUtcClockOffsetMs(int64_t offsetMs)
{
    g_offsetMs.store(offsetMs);
    reanchorSteadyClock();
}

//---------------------------------------------------------------

int64_t steadyCorrectedNowMs()
{
    std::lock_guard<std::mutex> l{g_anchorMutex};
    if (!g_anchored)
    {
        anchorLocked();
    }
    return g_anchorCorrectedMs+(steadyNowMs()-g_anchorSteadyMs);
}

//---------------------------------------------------------------

void reanchorSteadyClock()
{
    std::lock_guard<std::mutex> l{g_anchorMutex};
    anchorLocked();
}

//---------------------------------------------------------------

void setSimulatedSystemSkewMs(int64_t skewMs)
{
    g_simulatedSkewMs.store(skewMs);
}

//---------------------------------------------------------------

int64_t utcClockShiftMs()
{
    return g_offsetMs.load(std::memory_order_relaxed)+g_simulatedSkewMs.load(std::memory_order_relaxed);
}

//---------------------------------------------------------------

HATN_COMMON_NAMESPACE_END
