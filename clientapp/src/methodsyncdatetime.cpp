/*
    Copyright (c) 2020 - current, Evgeny Sidorov (decfile.com), All rights reserved.

    Distributed under the Boost Software License, Version 1.0. (See accompanying
    file LICENSE or copy at http://www.boost.org/LICENSE_1_0.txt)

*/

/****************************************************************************/
/*

*/
/** @file clientapp/methodsyncdatetime.сpp
  *
  */

#include <hatn/common/clockoffset.h>

#include <hatn/dataunit/syntax.h>

#include <hatn/clientapp/eventdispatcher.h>
#include <hatn/clientapp/methodsyncdatetime.h>
#include <hatn/clientapp/systemservice.h>

#include <hatn/dataunit/ipp/syntax.ipp>

HATN_CLIENTAPP_NAMESPACE_BEGIN

HDU_UNIT(sync_datetime,
    HDU_FIELD(utc,TYPE_DATETIME,1)
    HDU_FIELD(local_tz_offset,TYPE_INT32,2)
)

//---------------------------------------------------------------

void MethodSyncDateTime::exec(
        common::SharedPtr<HATN_APP_NAMESPACE::AppEnv> env,
        common::SharedPtr<Context> ctx,
        Request request,
        Callback callback
    )
{
    HATN_CTX_SCOPE("syncdatetime::exec")

    auto msg=request.message.as<sync_datetime::managed>();

    const auto& utc=msg->fieldValue(sync_datetime::utc);
    const auto utcMs=utc.isNull()?int64_t{0}:utc.toEpochMs();
    const auto tzOffset=msg->fieldValue(sync_datetime::local_tz_offset);

    // what the platform reads from its clock against what this process reads from the same clock: a difference
    // means that the clock moved after the platform took its reading, or that the platform sent a wrong time
    HATN_CTX_DEBUG_RECORDS(1,"date time updated",
                           {"utc",utc.isNull()?std::string{}:utc.toIsoString()},
                           {"local_tz_offset",tzOffset},
                           {"os_clock_diff_ms",utcMs==0?int64_t{0}:utcMs-common::rawSystemNowMs()})

    // The correction of the clock needs a trusted time source (a server), which this library does not know, so the
    // report goes to whoever has one: the application subscribes to the event. The offset is not answered here, it
    // is published by the application when it changes.
    auto app=clientApp(env,ctx);
    if (app!=nullptr)
    {
        auto event=std::make_shared<Event>();
        event->category=EventCategory;
        event->event=EventChanged;
        event->parameters[ParameterUtcMs]=std::to_string(utcMs);
        event->parameters[ParameterLocalTzOffset]=std::to_string(tzOffset);
        app->eventDispatcher().publish(env,ctx,event);
    }

    callback(Error{},Response{});
}

//---------------------------------------------------------------

std::string MethodSyncDateTime::messageType() const
{
    return messageTypeT<sync_datetime::conf>();
}

//---------------------------------------------------------------

MessageBuilderFn MethodSyncDateTime::messageBuilder() const
{
    return messageBuilderT<sync_datetime::managed>();
}

//---------------------------------------------------------------

HATN_CLIENTAPP_NAMESPACE_END

