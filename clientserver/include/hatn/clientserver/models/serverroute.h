/*
    Copyright (c) 2024 - current, Evgeny Sidorov (decfile.com), All rights reserved.

    {{LICENSE}}
*/

/****************************************************************************/
/*

*/
/** @file clientserver/models/serverroute.h
  */

/****************************************************************************/

#ifndef HATNCLIENTSERVERMODELSSERVERROUTE_H
#define HATNCLIENTSERVERMODELSSERVERROUTE_H

#include <hatn/network/ipendpoint.h>

#include <hatn/clientserver/clientserver.h>
#include <hatn/clientserver/auth/authprotocol.h>
#include <hatn/clientserver/models/serverhost.h>

HATN_CLIENT_SERVER_NAMESPACE_BEGIN

constexpr const char* RouteProtocolTcp="tcp";
constexpr const char* RouteProtocolTls="tls";
constexpr const char* RouteProtocolGrpc="grpc";

HDU_UNIT(
    server_node,
    HDU_FIELD(name,TYPE_STRING,1)
    HDU_REPEATED_FIELD(hosts,server_host::TYPE,2)
    HDU_FIELD(protocol,TYPE_STRING,3,false,RouteProtocolGrpc)
    HDU_FIELD(certificate_chain,TYPE_STRING,4)
    HDU_FIELD(auth_protocol,TYPE_STRING,5,false,AUTH_PROTOCOL_HATN_SHARED_SECRET)
    HDU_FIELD(auth_protocol_version,TYPE_UINT32,6,false,AUTH_PROTOCOL_HATN_SHARED_SECRET_VERSION)
    HDU_FIELD(auth_token1,TYPE_STRING,7)
    HDU_FIELD(auth_token2,TYPE_STRING,8)
    HDU_FIELD(auth_token3,TYPE_STRING,9)
    HDU_FIELD(auth_token4,TYPE_STRING,10)
    HDU_FIELD(no_tls,TYPE_BOOL,11)
    // DER certificates the client accepts as trust anchors; when present the only source of trust, certificate_chain is
    // then derived from them (whitem/docs/server-certificates-architecture.md §3). 13 is reserved for use_system_ca,
    // 14 for the signed trust set.
    HDU_REPEATED_FIELD(trust_anchors,TYPE_BYTES,12)
)

HATN_CLIENT_SERVER_NAMESPACE_END

#endif // HATNCLIENTSERVERMODELSSERVERROUTE_H
