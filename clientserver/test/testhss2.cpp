/*
    Copyright (c) 2024 - current, Evgeny Sidorov (decfile.com), All rights reserved.

    {{LICENSE}}
*/

/****************************************************************************/
/*

*/
/** @file clientserver/test/testhss2.cpp
  *
  * Sign-in v2 (hss version 2). The vectors are those of the server's protocol document and server tests.
  */

/****************************************************************************/

#include <memory>
#include <string>

#include <boost/test/unit_test.hpp>

#include <hatn_test_config.h>

#include <hatn/common/containerutils.h>

#include <hatn/crypt/cryptplugin.h>
#include <hatn/crypt/ciphersuite.h>

#include <hatn/clientserver/auth/authprotocolhss2.h>
#include <hatn/clientserver/auth/clientauthprotocolsharedsecret.h>
#include <hatn/clientserver/auth/hss2.h>
#include <hatn/clientserver/auth/signingenerationstore.h>

#include <hatn/test/multithreadfixture.h>

#include <initcryptplugin.h>

#include <hatn/dataunit/ipp/syntax.ipp>
#include <hatn/dataunit/ipp/wirebuf.ipp>

namespace hatn {

namespace test {

HATN_COMMON_USING
HATN_CRYPT_USING
HATN_CLIENT_SERVER_USING

namespace {

constexpr const char* Hss2Suite=R"({
  "id":"hss2suite",
  "aead":"chacha20-poly1305",
  "pbkdf":"pbkdf2/sha256",
  "digest":"sha256",
  "mac":"HMAC/sha256",
  "hkdf":"sha256"
})";

constexpr const char* Secret="correct horse battery staple";
constexpr const char* Salt="Xb2kPq9rTzAm4Cde";
constexpr const char* Login="login1";
constexpr const char* Topic="topic1";
constexpr const char* ServerNonce="000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";
constexpr const char* ClientNonce="202122232425262728292a2b2c2d2e2f303132333435363738393a3b3c3d3e3f";
constexpr const char* Generation="a0a1a2a3a4a5a6a7a8a9aaabacadaeaf";
constexpr const char* NewGeneration="b0b1b2b3b4b5b6b7b8b9babbbcbdbebf";

constexpr const char* K="bad5eb4c5f8ce574ce0d7c09e42e8fa732129226de16eeb76f270b75938c76ff";
constexpr const char* ClientKey="e2844ef4b57009bce94585250a5d33fd3eaf305066c9fc8647d55de93b93b48f";
constexpr const char* StoredKey="9acf3f343a34b670079b287b47adfae33d50ab92f4b3c41b40dbe1b68b8109a1";
constexpr const char* ServerKey="f82a067f950c6182a91665281d32adeee07dbd085f537f41ce14a1cdcfe01805";
constexpr const char* AuthMessage=
    "68737332000000066c6f67696e3100000006746f70696331000000105862326b50713972547a416d344364650000002000"
    "0102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f00000020202122232425262728292a2b2c2d"
    "2e2f303132333435363738393a3b3c3d3e3f00000010a0a1a2a3a4a5a6a7a8a9aaabacadaeaf";
constexpr const char* Proof="56edc94b569d15376e24a5581bf8257cf1ba98b25444af591ba371bc9271e421";
constexpr const char* ServerSignature="8e11e84e62d7c397efe94b0a4541fc7adc0963b83ae94311f4fce76dff11bdcf";
constexpr const char* ProofEmptyGeneration="338d1bf3f5a9b8b0ca5980bf9f6c49366e4fd494a035185bcacd1dfcd324f37a";

std::string toHex(const ByteArray& raw)
{
    std::string hex;
    ContainerUtils::rawToHex(raw.stringView(),hex,true);
    return hex;
}

ByteArray fromHex(const std::string& hex)
{
    ByteArray raw;
    ContainerUtils::hexToRaw(hex,raw);
    return raw;
}

lib::string_view view(const ByteArray& raw)
{
    return lib::string_view{raw.data(),raw.size()};
}

std::shared_ptr<CipherSuites> prepareHss2Suites(std::shared_ptr<CryptPlugin>& plugin)
{
    auto engine=std::make_shared<CryptEngine>(plugin.get());
    auto suites=std::make_shared<CipherSuites>();
    suites->setDefaultEngine(engine);

    auto suite=std::make_shared<CipherSuite>();
    auto ec=suite->loadFromJSON(std::string{Hss2Suite});
    HATN_TEST_EC(ec)
    BOOST_REQUIRE(!ec);
    suites->addSuite(suite);
    suites->setDefaultSuite(suite);
    return suites;
}

//! A store that is only given to the handler: its turns are never begun.
class IdleGenerationStore : public SigninGenerationStore
{
    public:

        void begin(SharedPtr<TaskContext>, BeginCb) override
        {}
};

void checkVectors(std::shared_ptr<CryptPlugin>& plugin)
{
    auto suites=prepareHss2Suites(plugin);
    const auto* suite=suites->suite(lib::string_view{});
    BOOST_REQUIRE(suite!=nullptr);

    // K as sign-in v1 computes it, with the cipher suite that the server does not name
    ClientAuthProtocolSharedSecretImpl auth{suites.get()};
    SecurePlainContainer secret;
    secret.loadContent(lib::string_view{Secret});
    auth.setSharedSecret(std::move(secret));
    ByteArray k;
    auto ec=auth.calculateMAC(Salt,k);
    HATN_TEST_EC(ec)
    BOOST_REQUIRE(!ec);
    BOOST_CHECK_EQUAL(toHex(k),std::string{K});

    Hss2Keys keys;
    ec=hss2DeriveKeys(suite,view(k),keys);
    HATN_TEST_EC(ec)
    BOOST_REQUIRE(!ec);
    BOOST_CHECK_EQUAL(toHex(keys.clientKey),std::string{ClientKey});
    BOOST_CHECK_EQUAL(toHex(keys.storedKey),std::string{StoredKey});
    BOOST_CHECK_EQUAL(toHex(keys.serverKey),std::string{ServerKey});

    auto serverNonce=fromHex(ServerNonce);
    auto clientNonce=fromHex(ClientNonce);
    auto generation=fromHex(Generation);
    auto newGeneration=fromHex(NewGeneration);

    ByteArray message;
    hss2AuthMessage(message,Login,Topic,Salt,view(serverNonce),view(clientNonce),view(generation));
    BOOST_CHECK_EQUAL(toHex(message),std::string{AuthMessage});

    ByteArray proof;
    ec=hss2Proof(suite,keys,message,proof);
    HATN_TEST_EC(ec)
    BOOST_REQUIRE(!ec);
    BOOST_CHECK_EQUAL(toHex(proof),std::string{Proof});

    // server signature
    auto signature=fromHex(ServerSignature);
    ec=hss2CheckServerSignature(suite,keys,message,view(newGeneration),view(signature));
    HATN_TEST_EC(ec)
    BOOST_CHECK(!ec);

    auto flipped=fromHex(ServerSignature);
    flipped.data()[flipped.size()-1]^=1;
    BOOST_CHECK(static_cast<bool>(hss2CheckServerSignature(suite,keys,message,view(newGeneration),view(flipped))));

    // neither a prefix of the signature nor an empty one is accepted
    lib::string_view truncated{signature.data(),signature.size()-1};
    BOOST_CHECK(static_cast<bool>(hss2CheckServerSignature(suite,keys,message,view(newGeneration),truncated)));
    BOOST_CHECK(static_cast<bool>(hss2CheckServerSignature(suite,keys,message,view(newGeneration),lib::string_view{})));

    // the signature covers the new generation
    BOOST_CHECK(static_cast<bool>(hss2CheckServerSignature(suite,keys,message,view(generation),view(signature))));

    // a login that has no generation yet
    ByteArray emptyGenerationMessage;
    hss2AuthMessage(emptyGenerationMessage,Login,Topic,Salt,view(serverNonce),view(clientNonce),lib::string_view{});
    auto emptyHex=toHex(emptyGenerationMessage);
    BOOST_CHECK_EQUAL(emptyHex,std::string{AuthMessage}.substr(0,std::string{AuthMessage}.size()-40)+"00000000");

    ByteArray emptyProof;
    ec=hss2Proof(suite,keys,emptyGenerationMessage,emptyProof);
    HATN_TEST_EC(ec)
    BOOST_REQUIRE(!ec);
    BOOST_CHECK_EQUAL(toHex(emptyProof),std::string{ProofEmptyGeneration});
}

}

BOOST_FIXTURE_TEST_SUITE(TestHss2,CryptTestFixture)

BOOST_AUTO_TEST_CASE(Vectors)
{
    CryptPluginTest::instance().eachPlugin<CryptTestTraits>(
        [](std::shared_ptr<CryptPlugin>& plugin)
        {
            checkVectors(plugin);
        }
    );
}

BOOST_AUTO_TEST_CASE(OfferV2OnlyWithGenerationStore)
{
    ClientAuthProtocolSharedSecretImpl auth;
    BOOST_CHECK(auth.acceptsProtocol(AUTH_PROTOCOL_HATN_SHARED_SECRET,AUTH_PROTOCOL_HATN_SHARED_SECRET_VERSION));
    BOOST_CHECK(!auth.acceptsProtocol(AUTH_PROTOCOL_HATN_SHARED_SECRET,AUTH_PROTOCOL_HATN_SHARED_SECRET_VERSION2));
    BOOST_CHECK(!auth.acceptsProtocol("other",AUTH_PROTOCOL_HATN_SHARED_SECRET_VERSION));

    auth_negotiate_request::managed withoutStore;
    auth.fillNegotiateProtocols(withoutStore);
    BOOST_CHECK_EQUAL(withoutStore.field(auth_negotiate_request::protocols).count(),static_cast<size_t>(0));

    auth.setSigninGenerationStore(std::make_shared<IdleGenerationStore>());
    BOOST_CHECK(auth.acceptsProtocol(AUTH_PROTOCOL_HATN_SHARED_SECRET,AUTH_PROTOCOL_HATN_SHARED_SECRET_VERSION2));
    BOOST_CHECK(auth.acceptsProtocol(AUTH_PROTOCOL_HATN_SHARED_SECRET,AUTH_PROTOCOL_HATN_SHARED_SECRET_VERSION));

    auth_negotiate_request::managed withStore;
    auth.fillNegotiateProtocols(withStore);
    const auto& protocols=withStore.field(auth_negotiate_request::protocols);
    BOOST_REQUIRE_EQUAL(protocols.count(),static_cast<size_t>(2));
    BOOST_CHECK_EQUAL(protocols.at(0).fieldValue(HATN_API_NAMESPACE::auth_protocol::version),AUTH_PROTOCOL_HATN_SHARED_SECRET_VERSION2);
    BOOST_CHECK_EQUAL(protocols.at(1).fieldValue(HATN_API_NAMESPACE::auth_protocol::version),AUTH_PROTOCOL_HATN_SHARED_SECRET_VERSION);
}

BOOST_AUTO_TEST_SUITE_END()

}

}
