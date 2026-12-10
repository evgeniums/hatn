/*
    Copyright (c) 2024 - current, Evgeny Sidorov (decfile.com), All rights reserved.

    {{LICENSE}}
*/

/****************************************************************************/
/*

*/
/** @file clientserver/auth/hss2.h
  *
  * Cryptography of sign-in v2 (hss version 2).
  *
  * K is the MAC of the salt with the shared secret, the same value sign-in v1 sends. Then
  *
  *   ClientKey  = HMAC-SHA256(K, "Client Key")
  *   StoredKey  = SHA256(ClientKey)
  *   ServerKey  = HMAC-SHA256(K, "Server Key")
  *   AuthMessage= "hss2" || lp(login) || lp(topic) || lp(salt) || lp(server_nonce) || lp(client_nonce) || lp(generation)
  *   proof      = ClientKey XOR HMAC-SHA256(StoredKey, AuthMessage)
  *   signature  = HMAC-SHA256(ServerKey, AuthMessage || lp(new_generation))
  *
  * where lp(x) is the length of x as 4 bytes big-endian followed by x. The hash functions are fixed by the
  * protocol; the suite only selects the crypto engine.
  */

/****************************************************************************/

#ifndef HATNCLIENTSERVERHSS2_H
#define HATNCLIENTSERVERHSS2_H

#include <hatn/common/error.h>
#include <hatn/common/bytearray.h>

#include <hatn/crypt/ciphersuite.h>

#include <hatn/clientserver/clientserver.h>

HATN_CLIENT_SERVER_NAMESPACE_BEGIN

constexpr const size_t Hss2ClientNonceSize=32;

struct Hss2Keys
{
    common::ByteArray clientKey;
    common::ByteArray storedKey;
    common::ByteArray serverKey;
};

//! Derive the keys of sign-in v2 from K.
HATN_CLIENT_SERVER_EXPORT Error hss2DeriveKeys(
    const crypt::CipherSuite* suite,
    lib::string_view k,
    Hss2Keys& keys
);

//! Make Hss2ClientNonceSize random bytes.
HATN_CLIENT_SERVER_EXPORT Error hss2ClientNonce(
    const crypt::CipherSuite* suite,
    common::ByteArray& nonce
);

//! Build AuthMessage. The login, topic and salt are the bytes of the strings as sent.
HATN_CLIENT_SERVER_EXPORT void hss2AuthMessage(
    common::ByteArray& message,
    lib::string_view login,
    lib::string_view topic,
    lib::string_view salt,
    lib::string_view serverNonce,
    lib::string_view clientNonce,
    lib::string_view generation
);

//! The proof the client sends.
HATN_CLIENT_SERVER_EXPORT Error hss2Proof(
    const crypt::CipherSuite* suite,
    const Hss2Keys& keys,
    const common::ByteArray& authMessage,
    common::ByteArray& proof
);

//! Check the signature of the server in constant time. An error means the answer must be dropped.
HATN_CLIENT_SERVER_EXPORT Error hss2CheckServerSignature(
    const crypt::CipherSuite* suite,
    const Hss2Keys& keys,
    const common::ByteArray& authMessage,
    lib::string_view newGeneration,
    lib::string_view signature
);

HATN_CLIENT_SERVER_NAMESPACE_END

#endif // HATNCLIENTSERVERHSS2_H
