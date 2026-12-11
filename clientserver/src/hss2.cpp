/*
    Copyright (c) 2024 - current, Evgeny Sidorov (decfile.com), All rights reserved.

    {{LICENSE}}
*/

/****************************************************************************/
/*

*/
/** @file clientserver/hss2.сpp
  *
  */

#include <hatn/logcontext/contextlogger.h>

#include <hatn/crypt/cryptplugin.h>
#include <hatn/crypt/cryptalgorithm.h>
#include <hatn/crypt/crypterror.h>
#include <hatn/crypt/securekey.h>
#include <hatn/crypt/digest.h>
#include <hatn/crypt/mac.h>

#include <hatn/clientserver/auth/hss2.h>

HATN_CLIENT_SERVER_NAMESPACE_BEGIN

namespace {

constexpr const char* Hss2MacName="HMAC/sha256";
constexpr const char* Hss2DigestName="sha256";

constexpr const char* Hss2ClientKeyLabel="Client Key";
constexpr const char* Hss2ServerKeyLabel="Server Key";
constexpr const char* Hss2AuthMessageLabel="hss2";

//! The engine of the suite's MAC, which also provides the fixed hash functions of the protocol.
Result<const crypt::CryptEngine*> suiteEngine(const crypt::CipherSuite* suite)
{
    if (suite==nullptr)
    {
        return crypt::cryptError(crypt::CryptError::UNKNOWN_CIPHER_SUITE);
    }
    crypt::CryptAlgorithmConstP macAlg=nullptr;
    auto ec=suite->macAlgorithm(macAlg);
    HATN_CHECK_EC(ec)
    return macAlg->engine();
}

Result<const crypt::CryptAlgorithm*> findAlgorithm(
        const crypt::CipherSuite* suite,
        crypt::CryptAlgorithm::Type type,
        const char* name
    )
{
    auto engine=suiteEngine(suite);
    HATN_CHECK_RESULT(engine)
    const auto* eng=*engine;
    crypt::CryptAlgorithmConstP alg=nullptr;
    auto ec=eng->plugin()->findAlgorithm(alg,type,name,eng->name());
    HATN_CHECK_EC(ec)
    return alg;
}

Error hmacSha256(
        const crypt::CipherSuite* suite,
        lib::string_view key,
        lib::string_view data,
        common::ByteArray& result
    )
{
    auto alg=findAlgorithm(suite,crypt::CryptAlgorithm::Type::MAC,Hss2MacName);
    HATN_CHECK_RESULT(alg)

    auto macKey=(*alg)->createMACKey();
    if (!macKey)
    {
        return crypt::cryptError(crypt::CryptError::NOT_SUPPORTED_BY_PLUGIN);
    }
    macKey->loadContent(key);

    auto mac=(*alg)->engine()->plugin()->createMAC(*alg);
    if (!mac)
    {
        return crypt::cryptError(crypt::CryptError::NOT_SUPPORTED_BY_PLUGIN);
    }
    mac->setKey(macKey.get());

    result.clear();
    return mac->runSign(data,result);
}

void appendField(common::ByteArray& message, lib::string_view field)
{
    auto size=static_cast<uint32_t>(field.size());
    const char length[4]={
        static_cast<char>((size>>24)&0xff),
        static_cast<char>((size>>16)&0xff),
        static_cast<char>((size>>8)&0xff),
        static_cast<char>(size&0xff)
    };
    message.append(length,sizeof(length));
    message.append(field.data(),field.size());
}

lib::string_view view(const common::ByteArray& buf) noexcept
{
    return lib::string_view{buf.data(),buf.size()};
}

}

//--------------------------------------------------------------------------

Error hss2DeriveKeys(
        const crypt::CipherSuite* suite,
        lib::string_view k,
        Hss2Keys& keys
    )
{
    HATN_CTX_SCOPE("hss2derivekeys")

    auto ec=hmacSha256(suite,k,Hss2ClientKeyLabel,keys.clientKey);
    HATN_CTX_CHECK_EC_MSG(ec,"failed to derive client key")
    ec=hmacSha256(suite,k,Hss2ServerKeyLabel,keys.serverKey);
    HATN_CTX_CHECK_EC_MSG(ec,"failed to derive server key")

    auto digestAlg=findAlgorithm(suite,crypt::CryptAlgorithm::Type::DIGEST,Hss2DigestName);
    HATN_CHECK_RESULT(digestAlg)
    keys.storedKey.clear();
    ec=crypt::Digest::digest(*digestAlg,keys.clientKey,keys.storedKey);
    HATN_CTX_CHECK_EC_MSG(ec,"failed to derive stored key")

    return OK;
}

//--------------------------------------------------------------------------

Error hss2ClientNonce(
        const crypt::CipherSuite* suite,
        common::ByteArray& nonce
    )
{
    auto engine=suiteEngine(suite);
    HATN_CHECK_RESULT(engine)
    nonce.resize(Hss2ClientNonceSize);
    return (*engine)->plugin()->randBytes(nonce.data(),nonce.size());
}

//--------------------------------------------------------------------------

void hss2AuthMessage(
        common::ByteArray& message,
        lib::string_view login,
        lib::string_view topic,
        lib::string_view salt,
        lib::string_view serverNonce,
        lib::string_view clientNonce,
        lib::string_view generation
    )
{
    message.clear();
    message.append(Hss2AuthMessageLabel,4);
    appendField(message,login);
    appendField(message,topic);
    appendField(message,salt);
    appendField(message,serverNonce);
    appendField(message,clientNonce);
    appendField(message,generation);
}

//--------------------------------------------------------------------------

Error hss2Proof(
        const crypt::CipherSuite* suite,
        const Hss2Keys& keys,
        const common::ByteArray& authMessage,
        common::ByteArray& proof
    )
{
    common::ByteArray clientSignature;
    auto ec=hmacSha256(suite,view(keys.storedKey),view(authMessage),clientSignature);
    HATN_CHECK_EC(ec)
    if (clientSignature.size()!=keys.clientKey.size())
    {
        return crypt::cryptError(crypt::CryptError::GENERAL_FAIL);
    }

    proof.resize(keys.clientKey.size());
    for (size_t i=0;i<proof.size();i++)
    {
        proof.data()[i]=static_cast<char>(keys.clientKey.data()[i]^clientSignature.data()[i]);
    }
    return OK;
}

//--------------------------------------------------------------------------

Error hss2CheckServerSignature(
        const crypt::CipherSuite* suite,
        const Hss2Keys& keys,
        const common::ByteArray& authMessage,
        lib::string_view newGeneration,
        lib::string_view signature
    )
{
    common::ByteArray signedMessage;
    signedMessage.append(authMessage.data(),authMessage.size());
    appendField(signedMessage,newGeneration);

    auto alg=findAlgorithm(suite,crypt::CryptAlgorithm::Type::MAC,Hss2MacName);
    HATN_CHECK_RESULT(alg)
    auto macKey=(*alg)->createMACKey();
    if (!macKey)
    {
        return crypt::cryptError(crypt::CryptError::NOT_SUPPORTED_BY_PLUGIN);
    }
    macKey->loadContent(view(keys.serverKey));

    auto mac=(*alg)->engine()->plugin()->createMAC(*alg);
    if (!mac)
    {
        return crypt::cryptError(crypt::CryptError::NOT_SUPPORTED_BY_PLUGIN);
    }
    mac->setKey(macKey.get());

    // compares in constant time and refuses a tag of any other length than the whole MAC
    return mac->runVerify(view(signedMessage),signature);
}

//--------------------------------------------------------------------------

HATN_CLIENT_SERVER_NAMESPACE_END
