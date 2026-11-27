/*
    Copyright (c) 2024 - current, Evgeny Sidorov (decfile.com), All rights reserved.

    {{LICENSE}}
*/

/****************************************************************************/
/*

*/
/** @file grpcclient/grpcproxy.cpp
  *
  *  Mirrors the choice made in gRPC core, http_proxy_mapper.cc.
  */

/****************************************************************************/

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <initializer_list>

#include <hatn/grpcclient/grpcproxy.h>

HATN_GRPCCLIENT_NAMESPACE_BEGIN

namespace {

//! The first of the variables that is set, even if it is set to an empty value.
const char* firstSetVariable(std::initializer_list<const char*> names, std::string& value)
{
    for (const auto* name : names)
    {
        const char* v=std::getenv(name);
        if (v!=nullptr)
        {
            value=v;
            return name;
        }
    }
    return nullptr;
}

std::string withoutCredentials(const std::string& url)
{
    auto begin=url.find("://");
    begin=(begin==std::string::npos) ? 0 : begin+3;
    auto end=url.find_first_of("/?#",begin);
    if (end==std::string::npos)
    {
        end=url.size();
    }
    const auto at=url.substr(begin,end-begin).rfind('@');
    if (at==std::string::npos)
    {
        return url;
    }
    return url.substr(0,begin)+url.substr(begin+at+1);
}

std::string_view hostOfTarget(std::string_view target)
{
    // [ipv6]:port
    if (!target.empty() && target.front()=='[')
    {
        const auto close=target.find(']');
        return close==std::string_view::npos ? target : target.substr(1,close-1);
    }
    const auto colon=target.find(':');
    // more than one colon: a bare IPv6 address, without port
    if (colon==std::string_view::npos || colon!=target.rfind(':'))
    {
        return target;
    }
    return target.substr(0,colon);
}

bool endsWithIgnoreCase(std::string_view text, std::string_view suffix)
{
    if (suffix.size()>text.size())
    {
        return false;
    }
    return std::equal(suffix.begin(),suffix.end(),text.end()-suffix.size(),[](unsigned char a, unsigned char b)
    {
        return std::tolower(a)==std::tolower(b);
    });
}

//! gRPC matches an entry of the list as a suffix of the host name.
bool isExcluded(std::string_view host, std::string_view list)
{
    while (!list.empty())
    {
        const auto comma=list.find(',');
        auto entry=list.substr(0,comma);
        list=(comma==std::string_view::npos) ? std::string_view{} : list.substr(comma+1);
        if (entry.empty())
        {
            continue;
        }
        while (!entry.empty() && std::isspace(static_cast<unsigned char>(entry.front())))
        {
            entry.remove_prefix(1);
        }
        while (!entry.empty() && std::isspace(static_cast<unsigned char>(entry.back())))
        {
            entry.remove_suffix(1);
        }
        if (endsWithIgnoreCase(host,entry))
        {
            return true;
        }
    }
    return false;
}

} // anonymous namespace

//--------------------------------------------------------------------------

EnvProxyInfo envProxyInfo(bool useEnvProxy, std::string_view target)
{
    EnvProxyInfo info;
    info.useEnvProxy=useEnvProxy;

    std::string value;
    const auto* variable=firstSetVariable({"grpc_proxy","https_proxy","http_proxy"},value);
    if (variable!=nullptr)
    {
        info.variable=variable;
        info.proxy=withoutCredentials(value);
    }
    firstSetVariable({"no_grpc_proxy","no_proxy"},info.noProxy);
    info.excluded=isExcluded(hostOfTarget(target),info.noProxy);

    return info;
}

//--------------------------------------------------------------------------

HATN_GRPCCLIENT_NAMESPACE_END
