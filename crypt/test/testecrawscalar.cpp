/*
    Copyright (c) 2020 - current, Evgeny Sidorov (decfile.com), All rights reserved.

    Distributed under the Boost Software License, Version 1.0. (See accompanying
    file LICENSE or copy at http://www.boost.org/LICENSE_1_0.txt)

*/

/****************************************************************************/

/*
 * Import of an elliptic curve private key from a raw scalar (ContainerFormat::RAW_PLAIN).
 *
 * The vectors are from RFC 5903 section 8 (ECP groups for IKE), checked independently with
 * point multiplication in a script when they were copied.
 */

#include <boost/test/unit_test.hpp>

#include <hatn_test_config.h>

#include <hatn/common/bytearray.h>
#include <hatn/common/format.h>
#include <hatn/common/makeshared.h>

#include <hatn/crypt/cryptplugin.h>
#include <hatn/crypt/ecdh.h>

#include <hatn/test/multithreadfixture.h>

#include "initcryptplugin.h"

namespace hatn {

using namespace common;
using namespace crypt;

namespace test {

namespace
{

struct EcVector
{
    const char* curve;
    const char* order; // n
    const char* generatorX;
    const char* i;
    const char* gix;
    const char* giy;
    const char* r;
    const char* grx;
    const char* gry;
    const char* girx;
};

const EcVector Vectors[]={
    {
        "prime256v1",
        "ffffffff00000000ffffffffffffffffbce6faada7179e84f3b9cac2fc632551",
        "6b17d1f2e12c4247f8bce6e563a440f277037d812deb33a0f4a13945d898c296",
        "c88f01f510d9ac3f70a292daa2316de544e9aab8afe84049c62a9c57862d1433",
        "dad0b65394221cf9b051e1feca5787d098dfe637fc90b9ef945d0c3772581180",
        "5271a0461cdb8252d61f1c456fa3e59ab1f45b33accf5f58389e0577b8990bb3",
        "c6ef9c5d78ae012a011164acb397ce2088685d8f06bf9be0b283ab46476bee53",
        "d12dfb5289c8d4f81208b70270398c342296970a0bccb74c736fc7554494bf63",
        "56fbf3ca366cc23e8157854c13c58d6aac23f046ada30f8353e74f33039872ab",
        "d6840f6b42f6edafd13116e0e12565202fef8e9ece7dce03812464d04b9442de"
    },
    {
        "secp384r1",
        "ffffffffffffffffffffffffffffffffffffffffffffffffc7634d81f4372ddf581a0db248b0a77aecec196accc52973",
        "aa87ca22be8b05378eb1c71ef320ad746e1d3b628ba79b9859f741e082542a385502f25dbf55296c3a545e3872760ab7",
        "099f3c7034d4a2c699884d73a375a67f7624ef7c6b3c0f160647b67414dce655e35b538041e649ee3faef896783ab194",
        "667842d7d180ac2cde6f74f37551f55755c7645c20ef73e31634fe72b4c55ee6de3ac808acb4bdb4c88732aee95f41aa",
        "9482ed1fc0eeb9cafc4984625ccfc23f65032149e0e144ada024181535a0f38eeb9fcff3c2c947dae69b4c634573a81c",
        "41cb0779b4bdb85d47846725fbec3c9430fab46cc8dc5060855cc9bda0aa2942e0308312916b8ed2960e4bd55a7448fc",
        "e558dbef53eecde3d3fccfc1aea08a89a987475d12fd950d83cfa41732bc509d0d1ac43a0336def96fda41d0774a3571",
        "dcfbec7aacf3196472169e838430367f66eebe3c6e70c416dd5f0c68759dd1fff83fa40142209dff5eaad96db9e6386c",
        "11187331c279962d93d604243fd592cb9d0a926f422e47187521287e7156c5c4d603135569b9e9d09cf5d4a270f59746"
    }
};

ByteArray fromHex(const std::string& hex)
{
    ByteArray b;
    ContainerUtils::hexToRaw(hex,b);
    return b;
}

std::string toHex(const char* data, size_t size)
{
    static const char* digits="0123456789abcdef";
    std::string result;
    for (size_t i=0;i<size;i++)
    {
        auto c=static_cast<uint8_t>(data[i]);
        result.push_back(digits[c>>4]);
        result.push_back(digits[c&0xF]);
    }
    return result;
}

//! Big-endian addition of a small number to a hex string of fixed width, for the order +- 1.
std::string addToHex(const std::string& hex, int delta)
{
    auto b=fromHex(hex);
    int carry=delta;
    for (size_t i=b.size();i>0 && carry!=0;i--)
    {
        int v=static_cast<uint8_t>(b.data()[i-1])+carry;
        carry=0;
        if (v<0)
        {
            v+=256;
            carry=-1;
        }
        else if (v>255)
        {
            v-=256;
            carry=1;
        }
        b.data()[i-1]=static_cast<char>(v);
    }
    return toHex(b.data(),b.size());
}

//! Public key in DER, which ends with the uncompressed point 04||x||y.
std::string publicPoint(const SharedPtr<PublicKey>& pub, size_t coordinateSize)
{
    ByteArray der;
    auto ec=pub->exportToBuf(der,ContainerFormat::DER);
    BOOST_REQUIRE(!ec);
    const size_t pointSize=1+2*coordinateSize;
    BOOST_REQUIRE_GT(der.size(),pointSize);
    return toHex(der.data()+der.size()-pointSize,pointSize);
}

SharedPtr<PrivateKey> importRaw(const CryptAlgorithm* alg, const std::string& hex, Error& ec)
{
    auto key=alg->createPrivateKey();
    BOOST_REQUIRE(!key.isNull());
    auto raw=fromHex(hex);
    ec=key->importFromBuf(raw,ContainerFormat::RAW_PLAIN);
    return key;
}

SharedPtr<PublicKey> derivePublic(CryptPlugin* plugin, const CryptAlgorithm* alg, const PrivateKey& key)
{
    auto pub=plugin->createPublicKey(alg);
    BOOST_REQUIRE(!pub.isNull());
    auto ec=pub->derive(key);
    BOOST_REQUIRE(!ec);
    return pub;
}

void checkVector(std::shared_ptr<CryptPlugin>& plugin, const EcVector& v)
{
    BOOST_TEST_MESSAGE(fmt::format("Raw scalar import, curve {}",v.curve));

    const CryptAlgorithm* alg=nullptr;
    auto ec=plugin->findAlgorithm(alg,CryptAlgorithm::Type::ECDH,v.curve);
    HATN_REQUIRE(!ec);

    const size_t coordinateSize=fromHex(v.i).size();

    // initiator and responder keys from raw scalars and their public keys
    auto privI=importRaw(alg,v.i,ec);
    BOOST_REQUIRE(!ec);
    auto privR=importRaw(alg,v.r,ec);
    BOOST_REQUIRE(!ec);
    auto pubI=derivePublic(plugin.get(),alg,*privI);
    auto pubR=derivePublic(plugin.get(),alg,*privR);

    BOOST_CHECK_EQUAL(publicPoint(pubI,coordinateSize),std::string("04")+v.gix+v.giy);
    BOOST_CHECK_EQUAL(publicPoint(pubR,coordinateSize),std::string("04")+v.grx+v.gry);

    // ECDH both ways gives the shared value of the RFC
    auto ecdhI=plugin->createECDH(alg);
    HATN_REQUIRE(ecdhI);
    ec=ecdhI->importState(privI);
    BOOST_REQUIRE(!ec);
    SharedPtr<DHSecret> secretI;
    ec=ecdhI->computeSecret(pubR,secretI);
    BOOST_REQUIRE(!ec);
    HATN_REQUIRE(!secretI.isNull());
    BOOST_CHECK_EQUAL(toHex(secretI->content().data(),secretI->content().size()),std::string(v.girx));

    auto ecdhR=plugin->createECDH(alg);
    HATN_REQUIRE(ecdhR);
    ec=ecdhR->importState(privR);
    BOOST_REQUIRE(!ec);
    SharedPtr<DHSecret> secretR;
    ec=ecdhR->computeSecret(pubI,secretR);
    BOOST_REQUIRE(!ec);
    HATN_REQUIRE(!secretR.isNull());
    BOOST_CHECK_EQUAL(toHex(secretR->content().data(),secretR->content().size()),std::string(v.girx));

    // export to DER and PEM and import back: the same public key
    for (auto format:{ContainerFormat::DER,ContainerFormat::PEM})
    {
        MemoryLockedArray exported;
        ec=privI->exportToBuf(exported,format,true);
        BOOST_REQUIRE(!ec);
        BOOST_CHECK(!exported.isEmpty());

        auto again=alg->createPrivateKey();
        HATN_REQUIRE(!again.isNull());
        ec=again->importFromBuf(exported,format);
        BOOST_REQUIRE(!ec);
        auto pubAgain=derivePublic(plugin.get(),alg,*again);
        BOOST_CHECK_EQUAL(publicPoint(pubAgain,coordinateSize),std::string("04")+v.gix+v.giy);
    }

    // scalar 1 gives the generator, also tests the leading zero bytes
    {
        std::string one(2*coordinateSize,'0');
        one.back()='1';
        auto key=importRaw(alg,one,ec);
        BOOST_REQUIRE(!ec);
        auto pub=derivePublic(plugin.get(),alg,*key);
        BOOST_CHECK_EQUAL(publicPoint(pub,coordinateSize).substr(0,2+2*coordinateSize),std::string("04")+v.generatorX);
    }

    // the order minus one is the largest valid scalar
    {
        auto key=importRaw(alg,addToHex(v.order,-1),ec);
        BOOST_CHECK(!ec);
        if (!ec)
        {
            auto pub=derivePublic(plugin.get(),alg,*key);
            BOOST_CHECK(!publicPoint(pub,coordinateSize).empty());
        }
    }

    // wrong scalars
    {
        importRaw(alg,std::string(2*coordinateSize,'0'),ec);
        BOOST_CHECK_MESSAGE(ec,"zero scalar must be rejected");

        importRaw(alg,v.order,ec);
        BOOST_CHECK_MESSAGE(ec,"scalar equal to the order must be rejected");

        importRaw(alg,addToHex(v.order,1),ec);
        BOOST_CHECK_MESSAGE(ec,"scalar above the order must be rejected");

        importRaw(alg,std::string(2*coordinateSize,'f'),ec);
        BOOST_CHECK_MESSAGE(ec,"scalar of all ones must be rejected");

        // wrong lengths
        importRaw(alg,std::string(v.i).substr(2),ec);
        BOOST_CHECK_MESSAGE(ec,"short scalar must be rejected");

        importRaw(alg,std::string(v.i)+"01",ec);
        BOOST_CHECK_MESSAGE(ec,"long scalar must be rejected");

        // a valid scalar with a leading zero byte is one byte too long: it must be rejected by
        // its length, not by the range check that the previous case fails anyway
        importRaw(alg,std::string("00")+v.i,ec);
        BOOST_CHECK_MESSAGE(ec,"long scalar with a leading zero byte must be rejected");

        importRaw(alg,std::string(),ec);
        BOOST_CHECK_MESSAGE(ec,"empty scalar must be rejected");
    }

    // a failed import leaves the key usable for a valid one
    {
        auto key=alg->createPrivateKey();
        HATN_REQUIRE(!key.isNull());
        auto bad=fromHex(std::string(2*coordinateSize,'0'));
        ec=key->importFromBuf(bad,ContainerFormat::RAW_PLAIN);
        BOOST_CHECK(ec);
        auto good=fromHex(v.i);
        ec=key->importFromBuf(good,ContainerFormat::RAW_PLAIN);
        BOOST_CHECK(!ec);
        auto pub=derivePublic(plugin.get(),alg,*key);
        BOOST_CHECK_EQUAL(publicPoint(pub,coordinateSize),std::string("04")+v.gix+v.giy);
    }

    // the encrypted raw format is not supported for EC keys
    {
        auto key=alg->createPrivateKey();
        HATN_REQUIRE(!key.isNull());
        auto raw=fromHex(v.i);
        ec=key->importFromBuf(raw,ContainerFormat::RAW_ENCRYPTED);
        BOOST_CHECK(ec);
    }
}

}

BOOST_FIXTURE_TEST_SUITE(TestEcRawScalar,CryptTestFixture)

BOOST_AUTO_TEST_CASE(CheckEcRawScalar)
{
    CryptPluginTest::instance().eachPlugin<CryptTestTraits>(
        [](std::shared_ptr<CryptPlugin>& plugin)
        {
            if (plugin->isFeatureImplemented(Crypt::Feature::ECDH))
            {
                for (const auto& v:Vectors)
                {
                    checkVector(plugin,v);
                }
            }
        }
    );
}

BOOST_AUTO_TEST_SUITE_END()

}
}
