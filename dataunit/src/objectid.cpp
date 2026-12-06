/*
    Copyright (c) 2020 - current, Evgeny Sidorov (decfile.com), All rights reserved.

    Distributed under the Boost Software License, Version 1.0. (See accompanying
    file LICENSE or copy at http://www.boost.org/LICENSE_1_0.txt)

*/

/** @file dataunit/objectid.cpp
  *
  *   Definition of ObjectId.
  *
  */

/****************************************************************************/

#if __cplusplus >= 201703L
#include <charconv>
#endif

#include <hatn/common/random.h>
#include <hatn/common/clockoffset.h>

#include <hatn/dataunit/objectid.h>

HATN_DATAUNIT_NAMESPACE_BEGIN

//---------------------------------------------------------------

void ObjectId::generate()
{
    static std::atomic<uint64_t> lastMs{0};
    static std::atomic<uint32_t> seq{1};
    // The time follows the steady clock, so that changes of the OS clock do not move the ids (commit 4ea38f92). It is
    // anchored to the corrected time of the application (hatn/common/clockoffset.h) and anchored anew whenever the
    // offset of the OS clock from the server clock is measured, otherwise ids would stay in the frame of a wrong
    // device clock for the whole run.
    int64_t now=common::steadyCorrectedNowMs();

    // ids never go back, even if a correction moved the time backwards: the order of new ids is the order of creation
    auto prevMs=lastMs.load();
    if (now<static_cast<int64_t>(prevMs))
    {
        now=static_cast<int64_t>(prevMs);
    }
    m_timepoint=static_cast<uint64_t>(now);
    auto prevSeq=seq.load();
    bool restartSeq{false};

    if (m_timepoint>prevMs)
    {
        if (lastMs.compare_exchange_strong(prevMs,m_timepoint))
        {
            if (seq.compare_exchange_strong(prevSeq,1))
            {
                restartSeq=true;
            }
        }
    }

    if (!restartSeq)
    {
        m_seq=seq.fetch_add(1)+1;
    }
    else
    {
        m_seq=1;
    }

    m_rand=common::Random::uniform(1,0xFFFFFFFF);
}

//---------------------------------------------------------------

bool ObjectId::parse(const common::ConstDataBuf &buf) noexcept
{
    if (buf.size()!=Length)
    {
        reset();
        return false;
    }

#if __cplusplus < 201703L
    try
    {
        std::string dtStr{buf.data(), DateTimeLength};
        m_timepoint=std::stoll(dtStr,nullptr,16);
        std::string seqStr{buf.data()+DateTimeLength, SeqLength};
        m_seq=std::stoll(seqStr,nullptr,16);
        std::string randStr{buf.data()+DateTimeLength+SeqLength, RandLength};
        m_rand=std::stoll(randStr,nullptr,16);
    }
    catch(...)
    {
        return false;
    }
#else

    auto r = std::from_chars(buf.data(), buf.data() + DateTimeLength, m_timepoint, 16);
    if (r.ec != std::errc())
    {
        reset();
        return false;
    }
    r = std::from_chars(r.ptr, r.ptr + SeqLength, m_seq, 16);
    if (r.ec != std::errc())
    {
        reset();
        return false;
    }
    r = std::from_chars(r.ptr, r.ptr + RandLength, m_rand, 16);
    if (r.ec != std::errc())
    {
        reset();
        return false;
    }

#endif

    return true;
}

void ObjectId::setDateTime(const common::DateTime& dt)
{
    m_timepoint=dt.toEpochMs();
}

//---------------------------------------------------------------

HATN_DATAUNIT_NAMESPACE_END
