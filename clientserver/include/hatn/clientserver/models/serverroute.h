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

/**
 * Signed revision of the trust anchors of a route hop (whitem/docs/server-certificates-architecture.md §4).
 *
 * The signature is made over a canonical encoding rebuilt from the fields, never over these serialized bytes.
 */
HDU_UNIT(
    trust_set,
    HDU_FIELD(rev,TYPE_UINT64,1)                // from 1
    HDU_REPEATED_FIELD(anchors,TYPE_BYTES,2)    // DER certificates
    HDU_REPEATED_FIELD(signers,TYPE_BYTES,3)    // SHA-256 of the DER of the anchors whose keys may sign the next set
    HDU_FIELD(signed_by,TYPE_BYTES,4)           // SHA-256 of the DER of the signing certificate
    HDU_FIELD(signature,TYPE_BYTES,5)
)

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
    // then derived from them (whitem/docs/server-certificates-architecture.md §3). 13 is reserved for use_system_ca.
    HDU_REPEATED_FIELD(trust_anchors,TYPE_BYTES,12)
    // The signed set the anchors come from, once the client has adopted one (§4); its anchors equal trust_anchors.
    HDU_FIELD(trust_set,trust_set::TYPE,14)
)

HATN_CLIENT_SERVER_NAMESPACE_END

#endif // HATNCLIENTSERVERMODELSSERVERROUTE_H
