/*
    Copyright (c) 2024 - current, Evgeny Sidorov (decfile.com), All rights reserved.

    {{LICENSE}}
*/

/****************************************************************************/
/*

*/
/** @file grpcclient/grpcproxy.h
  *
  *  Which HTTP proxy the gRPC library takes from the environment.
  *
  *  On its own, without any setting of the application, the gRPC library sends its connections through an
  *  HTTP CONNECT proxy named by an environment variable: grpc_proxy, else https_proxy, else http_proxy.
  *  Hosts listed in no_grpc_proxy (else no_proxy) go direct. Other programs do not read the variables the
  *  same way (curl ignores http_proxy for https URLs), so a stale variable can break the application alone.
  *  The transport therefore switches this off unless grpc_config::use_env_proxy is true.
  *
  *  The interface is free of gRPC types.
  */

/****************************************************************************/

#ifndef HATNGRPCPROXY_H
#define HATNGRPCPROXY_H

#include <string>
#include <string_view>

#include <hatn/grpcclient/grpcclientdefs.h>

HATN_GRPCCLIENT_NAMESPACE_BEGIN

//! Proxy settings of the environment, as they apply to one target.
struct EnvProxyInfo
{
    //! Name of the variable the proxy is taken from, empty if none of them is set.
    std::string variable;
    //! Value of that variable, without user name and password.
    std::string proxy;
    //! Value of no_grpc_proxy, else of no_proxy.
    std::string noProxy;
    //! Setting of the application: false means the environment is ignored.
    bool useEnvProxy=false;
    //! The host of the target is listed in noProxy. Subnets (CIDR) of the list are not evaluated.
    bool excluded=false;

    //! True if connections to the target go through the proxy.
    bool inUse() const
    {
        // gRPC connects directly if the value is empty or is not an http URL
        constexpr std::string_view HttpScheme{"http://"};
        return useEnvProxy
               && !excluded
               && proxy.size()>HttpScheme.size()
               && std::string_view{proxy}.substr(0,HttpScheme.size())==HttpScheme;
    }

    //! "variable=proxy" if the proxy is in use, else empty.
    std::string description() const
    {
        if (!inUse())
        {
            return std::string{};
        }
        return variable+"="+proxy;
    }
};

/**
 * @brief Read the proxy settings of the environment the way the gRPC library does.
 * @param useEnvProxy Value of grpc_config::use_env_proxy.
 * @param target Server as "host" or "host:port", checked against the exclusion list.
 */
HATN_GRPCCLIENT_EXPORT EnvProxyInfo envProxyInfo(bool useEnvProxy, std::string_view target);

HATN_GRPCCLIENT_NAMESPACE_END

#endif // HATNGRPCPROXY_H
