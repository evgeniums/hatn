/*
    Copyright (c) 2020 - current, Evgeny Sidorov (decfile.com), All rights reserved.

    Distributed under the Boost Software License, Version 1.0. (See accompanying
    file LICENSE or copy at http://www.boost.org/LICENSE_1_0.txt)

*/

/****************************************************************************/
/*

*/
/** @file clientapp/methodnetworkstatus.h
  *
  */

/****************************************************************************/

#ifndef HATNMETHODSYNCDATETIME_H
#define HATNMETHODSYNCDATETIME_H

#include <hatn/clientapp/bridgemethod.h>

HATN_CLIENTAPP_NAMESPACE_BEGIN

class SystemService;

class HATN_CLIENTAPP_EXPORT MethodSyncDateTime : public BridgeMethod<SystemService>
{
    public:

        constexpr static const char* Name="sync_datetime";

        //! The event that the method publishes on the application event dispatcher: the platform reports that the OS
        //! clock or the time zone changed. The application that keeps the clock in step with a server subscribes to it.
        //! Parameters (Event::parameters), all decimal strings:
        //!  - "utc_ms": the UTC time that the platform reads from its own clock, milliseconds since the epoch;
        //!  - "local_tz_offset": the offset of the local time zone from UTC in minutes.
        constexpr static const char* EventCategory="system_datetime";
        constexpr static const char* EventChanged="changed";
        constexpr static const char* ParameterUtcMs="utc_ms";
        constexpr static const char* ParameterLocalTzOffset="local_tz_offset";

        MethodSyncDateTime(SystemService* service) : BridgeMethod<SystemService>(service,Name)
        {}

        virtual void exec(
            common::SharedPtr<HATN_APP_NAMESPACE::AppEnv> env,
            common::SharedPtr<Context> ctx,
            Request request,
            Callback callback
        ) override;

        virtual std::string messageType() const override;

        virtual MessageBuilderFn messageBuilder() const override;
};

HATN_CLIENTAPP_NAMESPACE_END

#endif // HATNMETHODSYNCDATETIME_H
