/*
    Copyright (c) 2024 - current, Evgeny Sidorov (decfile.com), All rights reserved.

    {{LICENSE}}
*/

/****************************************************************************/
/*

*/
/** @file clientserver/auth/authprotocolhss2.h
  *
  * Wire units of sign-in v2 (hss version 2).
  *
  * They are kept out of authprotocol.h, which is included very widely. The field numbers are those of the
  * messages AuthHss2Challenge, AuthHssCheck and AuthComplete of the server.
  */

/****************************************************************************/

#ifndef HATNCLIENTSERVERAUTHPROTOCOLHSS2_H
#define HATNCLIENTSERVERAUTHPROTOCOLHSS2_H

#include <hatn/clientserver/auth/authprotocol.h>

HATN_CLIENT_SERVER_NAMESPACE_BEGIN

constexpr static const uint32_t AUTH_PROTOCOL_HATN_SHARED_SECRET_VERSION2=2;

//! The challenge of the negotiate answer. The token comes in auth_negotiate_response itself.
HDU_UNIT(auth_hss2_challenge,
    HDU_FIELD(salt,TYPE_BYTES,1)
    HDU_FIELD(server_nonce,TYPE_BYTES,2)
    HDU_FIELD(cipher_suite,TYPE_STRING,3)
)

//! The sign-in request. It is auth_hss_check without a mac and with a proof.
HDU_UNIT(auth_hss2_check,
    HDU_FIELD(token,TYPE_BYTES,1)

    HDU_FIELD(login,TYPE_STRING,3)
    HDU_FIELD(topic,TYPE_STRING,4)

    HDU_FIELD(client_nonce,TYPE_BYTES,5)
    HDU_FIELD(generation,TYPE_BYTES,6)
    HDU_FIELD(proof,TYPE_BYTES,7)
)

//! auth_complete as sign-in v2 answers it. The session sees it as auth_complete, which skips fields 3 and 4.
HDU_UNIT(auth_hss2_complete,
    HDU_FIELD(session_token,auth_token::TYPE,1)
    HDU_FIELD(refresh_token,auth_token::TYPE,2)
    HDU_FIELD(server_signature,TYPE_BYTES,3)
    HDU_FIELD(generation,TYPE_BYTES,4)
)

HATN_CLIENT_SERVER_NAMESPACE_END

#endif // HATNCLIENTSERVERAUTHPROTOCOLHSS2_H
