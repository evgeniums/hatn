/*
    Copyright (c) 2020 - current, Evgeny Sidorov (decfile.com), All rights reserved.

    Distributed under the Boost Software License, Version 1.0. (See accompanying
    file LICENSE or copy at http://www.boost.org/LICENSE_1_0.txt)

*/

/****************************************************************************/
/** @file crypt/slip39.cpp
  *
  *   SLIP-39: Shamir's secret sharing of a master secret with mnemonic shares.
  *
  *   A port of https://github.com/trezor/python-shamir-mnemonic (MIT), checks are made in the order of the
  *   reference implementation.
  */

/****************************************************************************/

#include <algorithm>
#include <cstring>
#include <map>

#include <hatn/common/translate.h>
#include <hatn/common/bytearray.h>

#include <hatn/crypt/cryptalgorithm.h>
#include <hatn/crypt/cryptplugin.h>
#include <hatn/crypt/securekey.h>
#include <hatn/crypt/hmac.h>
#include <hatn/crypt/pbkdf.h>

#include <hatn/crypt/slip39.h>

HATN_CRYPT_NAMESPACE_BEGIN

namespace slip39 {

namespace detail {
extern const char* const WordList[1024];
}

/********************** Slip39ErrorCategory **************************/

//---------------------------------------------------------------
Slip39ErrorCategory& Slip39ErrorCategory::getCategory() noexcept
{
    static Slip39ErrorCategory inst;
    return inst;
}

//---------------------------------------------------------------
std::string Slip39ErrorCategory::message(int code) const
{
    std::string result;
    switch (code)
    {
        HATN_SLIP39_ERRORS(HATN_ERROR_MESSAGE)

        default:
            result=_TR("unknown error");
    }
    return result;
}

//---------------------------------------------------------------
const char* Slip39ErrorCategory::codeString(int code) const
{
    return errorString(code,Slip39ErrorStrings);
}

namespace {

constexpr const size_t RadixBits=10;
constexpr const size_t IdExpLengthWords=2;
constexpr const size_t ChecksumLengthWords=3;
constexpr const size_t MetadataLengthWords=IdExpLengthWords+2+ChecksumLengthWords;
constexpr const size_t MinMnemonicLengthWords=MetadataLengthWords+13; // 128 bits in words
constexpr const size_t DigestLengthBytes=4;
constexpr const size_t RoundCount=4;
constexpr const uint8_t SecretIndex=255;
constexpr const uint8_t DigestIndex=254;
constexpr const uint32_t BaseIterationCount=10000;
constexpr const size_t PbkdfKeyBytes=32; // key size of aes-256-cbc that holds the PBKDF output

constexpr const char* CustomizationOrig="shamir";
constexpr const char* CustomizationExtendable="shamir_extendable";

using Bytes=common::MemoryLockedArray;

inline uint8_t* u8(Bytes& b) noexcept
{
    return reinterpret_cast<uint8_t*>(b.data());
}

inline const uint8_t* u8(const Bytes& b) noexcept
{
    return reinterpret_cast<const uint8_t*>(b.data());
}

/********************** GF(256) **************************/

struct GfTables
{
    uint8_t exp[255];
    uint8_t log[256];

    GfTables()
    {
        std::memset(exp,0,sizeof(exp));
        std::memset(log,0,sizeof(log));

        unsigned poly=1;
        for (unsigned i=0;i<255;i++)
        {
            exp[i]=static_cast<uint8_t>(poly);
            log[poly]=static_cast<uint8_t>(i);

            // multiply by the polynomial x+1
            poly=(poly<<1)^poly;

            // reduce by x^8 + x^4 + x^3 + x + 1
            if (poly&0x100)
            {
                poly^=0x11B;
            }
        }
    }
};

const GfTables& gf() noexcept
{
    static const GfTables tables;
    return tables;
}

struct RawShare
{
    uint8_t x=0;
    Bytes data;
};

/********************** RS1024 **************************/

uint32_t polymod(const std::vector<uint32_t>& values) noexcept
{
    static const uint32_t gen[10]={
        0xE0E040,
        0x1C1C080,
        0x3838100,
        0x7070200,
        0xE0E0009,
        0x1C0C2412,
        0x38086C24,
        0x3090FC48,
        0x21B1F890,
        0x3F3F120
    };

    uint32_t chk=1;
    for (auto v:values)
    {
        uint32_t b=chk>>20;
        chk=((chk&0xFFFFF)<<10)^v;
        for (size_t i=0;i<10;i++)
        {
            if ((b>>i)&1)
            {
                chk^=gen[i];
            }
        }
    }
    return chk;
}

std::vector<uint32_t> checksumPrefix(bool extendable)
{
    const char* cs=extendable?CustomizationExtendable:CustomizationOrig;
    std::vector<uint32_t> values;
    for (const char* c=cs;*c!='\0';++c)
    {
        values.push_back(static_cast<uint8_t>(*c));
    }
    return values;
}

bool verifyChecksum(const std::vector<uint16_t>& data, bool extendable)
{
    auto values=checksumPrefix(extendable);
    values.insert(values.end(),data.begin(),data.end());
    return polymod(values)==1;
}

void createChecksum(const std::vector<uint16_t>& data, bool extendable, uint16_t out[ChecksumLengthWords])
{
    auto values=checksumPrefix(extendable);
    values.insert(values.end(),data.begin(),data.end());
    for (size_t i=0;i<ChecksumLengthWords;i++)
    {
        values.push_back(0);
    }
    uint32_t pm=polymod(values)^1;
    for (size_t i=0;i<ChecksumLengthWords;i++)
    {
        out[i]=static_cast<uint16_t>((pm>>(RadixBits*(ChecksumLengthWords-1-i)))&1023);
    }
}

/********************** Shamir **************************/

common::Error interpolate(const std::vector<RawShare>& shares, uint8_t x, Bytes& result)
{
    for (size_t i=0;i<shares.size();i++)
    {
        for (size_t j=i+1;j<shares.size();j++)
        {
            if (shares[i].x==shares[j].x)
            {
                return slip39Error(Slip39Error::DUPLICATE_INDEX);
            }
        }
    }
    const size_t length=shares.front().data.size();
    for (const auto& share:shares)
    {
        if (share.data.size()!=length)
        {
            return slip39Error(Slip39Error::WRONG_VALUE_LENGTH);
        }
    }

    for (const auto& share:shares)
    {
        if (share.x==x)
        {
            result=share.data;
            return common::Error();
        }
    }

    const auto& tables=gf();

    // logarithm of the product of (x_i - x)
    int logProd=0;
    for (const auto& share:shares)
    {
        logProd+=tables.log[share.x^x];
    }

    Bytes out;
    out.resize(length);
    std::memset(out.data(),0,length);

    for (const auto& share:shares)
    {
        int sumOther=0;
        for (const auto& other:shares)
        {
            sumOther+=tables.log[share.x^other.x];
        }

        // logarithm of the Lagrange basis polynomial evaluated at x
        int logBasis=(logProd-tables.log[share.x^x]-sumOther)%255;
        if (logBasis<0)
        {
            logBasis+=255;
        }

        const uint8_t* src=u8(share.data);
        uint8_t* dst=u8(out);
        for (size_t k=0;k<length;k++)
        {
            if (src[k]!=0)
            {
                dst[k]^=tables.exp[(tables.log[src[k]]+logBasis)%255];
            }
        }
    }

    result=std::move(out);
    return common::Error();
}

common::Error createDigest(CryptPlugin* plugin, const Bytes& randomPart, const Bytes& secret, uint8_t digest[DigestLengthBytes])
{
    const CryptAlgorithm* alg=nullptr;
    auto ec=plugin->findAlgorithm(alg,CryptAlgorithm::Type::HMAC,"hmac/sha256");
    if (ec)
    {
        return ec;
    }
    MACKey key(randomPart.data(),randomPart.size(),ContainerFormat::RAW_PLAIN);
    common::ByteArray result;
    ec=HMAC::hmac(alg,&key,common::ConstDataBuf(secret.data(),secret.size()),result);
    if (ec)
    {
        return ec;
    }
    if (result.size()<DigestLengthBytes)
    {
        return slip39Error(Slip39Error::DIGEST_MISMATCH);
    }
    std::memcpy(digest,result.data(),DigestLengthBytes);
    return common::Error();
}

common::Error randomBytes(CryptPlugin* plugin, size_t size, Bytes& out)
{
    out.resize(size);
    if (size==0)
    {
        return common::Error();
    }
    return plugin->randBytes(out.data(),size);
}

common::Error splitSecret(CryptPlugin* plugin, size_t threshold, size_t shareCount, const Bytes& secret, std::vector<RawShare>& shares)
{
    if (threshold<1 || threshold>shareCount || shareCount>MaxMemberCount)
    {
        return slip39Error(Slip39Error::INVALID_PARAMETERS);
    }

    shares.clear();

    // if the threshold is 1, then the digest of the shared secret is not used
    if (threshold==1)
    {
        for (size_t i=0;i<shareCount;i++)
        {
            RawShare share;
            share.x=static_cast<uint8_t>(i);
            share.data=secret;
            shares.push_back(std::move(share));
        }
        return common::Error();
    }

    const size_t randomShareCount=threshold-2;
    std::vector<RawShare> result;
    for (size_t i=0;i<randomShareCount;i++)
    {
        RawShare share;
        share.x=static_cast<uint8_t>(i);
        auto ec=randomBytes(plugin,secret.size(),share.data);
        if (ec)
        {
            return ec;
        }
        result.push_back(std::move(share));
    }

    Bytes randomPart;
    auto ec=randomBytes(plugin,secret.size()-DigestLengthBytes,randomPart);
    if (ec)
    {
        return ec;
    }
    uint8_t digest[DigestLengthBytes];
    ec=createDigest(plugin,randomPart,secret,digest);
    if (ec)
    {
        return ec;
    }

    std::vector<RawShare> base=result;
    {
        RawShare digestShare;
        digestShare.x=DigestIndex;
        digestShare.data.resize(secret.size());
        std::memcpy(digestShare.data.data(),digest,DigestLengthBytes);
        std::memcpy(digestShare.data.data()+DigestLengthBytes,randomPart.data(),randomPart.size());
        base.push_back(std::move(digestShare));

        RawShare secretShare;
        secretShare.x=SecretIndex;
        secretShare.data=secret;
        base.push_back(std::move(secretShare));
    }

    for (size_t i=randomShareCount;i<shareCount;i++)
    {
        RawShare share;
        share.x=static_cast<uint8_t>(i);
        ec=interpolate(base,share.x,share.data);
        if (ec)
        {
            return ec;
        }
        result.push_back(std::move(share));
    }

    shares=std::move(result);
    return common::Error();
}

common::Error recoverSecret(CryptPlugin* plugin, size_t threshold, const std::vector<RawShare>& shares, Bytes& secret)
{
    // if the threshold is 1, then the digest of the shared secret is not used
    if (threshold==1)
    {
        secret=shares.front().data;
        return common::Error();
    }

    Bytes shared;
    auto ec=interpolate(shares,SecretIndex,shared);
    if (ec)
    {
        return ec;
    }
    Bytes digestShare;
    ec=interpolate(shares,DigestIndex,digestShare);
    if (ec)
    {
        return ec;
    }
    if (digestShare.size()<=DigestLengthBytes)
    {
        return slip39Error(Slip39Error::DIGEST_MISMATCH);
    }

    Bytes randomPart(digestShare.data()+DigestLengthBytes,digestShare.size()-DigestLengthBytes);
    uint8_t digest[DigestLengthBytes];
    ec=createDigest(plugin,randomPart,shared,digest);
    if (ec)
    {
        return ec;
    }
    if (std::memcmp(digest,digestShare.data(),DigestLengthBytes)!=0)
    {
        return slip39Error(Slip39Error::DIGEST_MISMATCH);
    }

    secret=std::move(shared);
    return common::Error();
}

/********************** Feistel cipher **************************/

common::Error roundFunction(
        CryptPlugin* plugin,
        uint8_t round,
        lib::string_view passphrase,
        uint8_t exponent,
        const std::string& salt,
        const Bytes& r,
        Bytes& out
    )
{
    const size_t outSize=r.size();
    if (outSize==0 || outSize>PbkdfKeyBytes)
    {
        return slip39Error(Slip39Error::INVALID_PARAMETERS);
    }

    // PBKDF2 output of any length is a prefix of the output of a longer one, so the output of the key size of the
    // cipher below is truncated to the length of r
    const CryptAlgorithm* cipherAlg=nullptr;
    auto ec=plugin->findAlgorithm(cipherAlg,CryptAlgorithm::Type::SENCRYPTION,"aes-256-cbc");
    if (ec)
    {
        return ec;
    }
    if (cipherAlg->keySize()!=PbkdfKeyBytes)
    {
        return slip39Error(Slip39Error::INVALID_PARAMETERS);
    }

    const uint64_t iterations=(static_cast<uint64_t>(BaseIterationCount)<<exponent)/RoundCount;
    std::string kdfName="pbkdf2/sha256/"+std::to_string(iterations);
    const CryptAlgorithm* kdfAlg=nullptr;
    ec=plugin->findAlgorithm(kdfAlg,CryptAlgorithm::Type::PBKDF,kdfName);
    if (ec)
    {
        return ec;
    }
    auto pbkdf=plugin->createPBKDF(cipherAlg,kdfAlg);
    if (pbkdf.isNull())
    {
        return slip39Error(Slip39Error::INVALID_PARAMETERS);
    }

    std::string password;
    password.push_back(static_cast<char>(round));
    password.append(passphrase.data(),passphrase.size());

    std::string fullSalt=salt;
    fullSalt.append(r.data(),r.size());

    common::SharedPtr<SymmetricKey> key;
    ec=pbkdf->derive(password.data(),password.size(),key,fullSalt);
    if (ec)
    {
        return ec;
    }
    if (key.isNull() || key->content().size()<outSize)
    {
        return slip39Error(Slip39Error::INVALID_PARAMETERS);
    }

    out.resize(outSize);
    std::memcpy(out.data(),key->content().data(),outSize);
    return common::Error();
}

//! Encryption and decryption differ only in the order of rounds.
common::Error feistel(
        CryptPlugin* plugin,
        const Bytes& input,
        lib::string_view passphrase,
        uint8_t exponent,
        uint16_t identifier,
        bool extendable,
        bool encrypt,
        Bytes& output
    )
{
    if (input.size()%2!=0 || input.size()==0)
    {
        return slip39Error(Slip39Error::INVALID_PARAMETERS);
    }

    std::string salt;
    if (!extendable)
    {
        salt=CustomizationOrig;
        salt.push_back(static_cast<char>((identifier>>8)&0xFF));
        salt.push_back(static_cast<char>(identifier&0xFF));
    }

    const size_t half=input.size()/2;
    Bytes l(input.data(),half);
    Bytes r(input.data()+half,half);

    for (size_t k=0;k<RoundCount;k++)
    {
        uint8_t round=static_cast<uint8_t>(encrypt?k:(RoundCount-1-k));
        Bytes f;
        auto ec=roundFunction(plugin,round,passphrase,exponent,salt,r,f);
        if (ec)
        {
            return ec;
        }

        Bytes newR;
        newR.resize(half);
        for (size_t i=0;i<half;i++)
        {
            newR.data()[i]=static_cast<char>(static_cast<uint8_t>(l.data()[i])^static_cast<uint8_t>(f.data()[i]));
        }
        l=std::move(r);
        r=std::move(newR);
    }

    output.resize(input.size());
    std::memcpy(output.data(),r.data(),half);
    std::memcpy(output.data()+half,l.data(),half);
    return common::Error();
}

bool isPrintableAscii(lib::string_view s) noexcept
{
    for (auto c:s)
    {
        auto u=static_cast<uint8_t>(c);
        if (u<32 || u>126)
        {
            return false;
        }
    }
    return true;
}

bool sameGroup(const Share& a, const Share& b) noexcept
{
    return a.identifier==b.identifier
           && a.extendable==b.extendable
           && a.iterationExponent==b.iterationExponent
           && a.groupIndex==b.groupIndex
           && a.groupThreshold==b.groupThreshold
           && a.groupCount==b.groupCount
           && a.memberThreshold==b.memberThreshold;
}

bool sameCommon(const Share& a, const Share& b) noexcept
{
    return a.identifier==b.identifier
           && a.extendable==b.extendable
           && a.iterationExponent==b.iterationExponent
           && a.groupThreshold==b.groupThreshold
           && a.groupCount==b.groupCount;
}

inline bool isSpace(char c) noexcept
{
    return c==' ' || c=='\t' || c=='\n' || c=='\r' || c=='\f' || c=='\v';
}

}

/********************** words **************************/

//---------------------------------------------------------------
size_t wordCount() noexcept
{
    return 1024;
}

//---------------------------------------------------------------
const char* word(size_t index) noexcept
{
    if (index>=1024)
    {
        return nullptr;
    }
    return detail::WordList[index];
}

//---------------------------------------------------------------
int wordIndex(lib::string_view w) noexcept
{
    // the longest word has 8 letters
    if (w.size()==0 || w.size()>8)
    {
        return -1;
    }
    char buf[9];
    for (size_t i=0;i<w.size();i++)
    {
        char c=w[i];
        if (c>='A' && c<='Z')
        {
            c=static_cast<char>(c-'A'+'a');
        }
        buf[i]=c;
    }
    buf[w.size()]='\0';

    const char* const* begin=detail::WordList;
    const char* const* end=detail::WordList+1024;
    const char* const* it=std::lower_bound(begin,end,static_cast<const char*>(buf),
                                           [](const char* a, const char* b)
                                           {
                                               return std::strcmp(a,b)<0;
                                           }
                                           );
    if (it==end || std::strcmp(*it,buf)!=0)
    {
        return -1;
    }
    return static_cast<int>(it-begin);
}

/********************** mnemonics **************************/

//---------------------------------------------------------------
common::Error decodeMnemonic(lib::string_view mnemonic, Share& share)
{
    std::vector<uint16_t> data;
    size_t pos=0;
    while (pos<mnemonic.size())
    {
        while (pos<mnemonic.size() && isSpace(mnemonic[pos]))
        {
            ++pos;
        }
        size_t start=pos;
        while (pos<mnemonic.size() && !isSpace(mnemonic[pos]))
        {
            ++pos;
        }
        if (pos>start)
        {
            int index=wordIndex(mnemonic.substr(start,pos-start));
            if (index<0)
            {
                return slip39Error(Slip39Error::INVALID_WORD);
            }
            data.push_back(static_cast<uint16_t>(index));
        }
    }

    if (data.size()<MinMnemonicLengthWords)
    {
        return slip39Error(Slip39Error::INVALID_LENGTH);
    }

    const size_t valueWords=data.size()-MetadataLengthWords;
    const size_t paddingLen=(RadixBits*valueWords)%16;
    if (paddingLen>8)
    {
        return slip39Error(Slip39Error::INVALID_LENGTH);
    }

    const uint32_t idExp=(static_cast<uint32_t>(data[0])<<RadixBits)|data[1];
    const uint16_t identifier=static_cast<uint16_t>(idExp>>5);
    const bool extendable=((idExp>>4)&1)!=0;
    const uint8_t exponent=static_cast<uint8_t>(idExp&15);

    if (!verifyChecksum(data,extendable))
    {
        return slip39Error(Slip39Error::INVALID_CHECKSUM);
    }

    const uint32_t params=(static_cast<uint32_t>(data[2])<<RadixBits)|data[3];
    const uint8_t groupIndex=static_cast<uint8_t>((params>>16)&15);
    const uint8_t groupThreshold=static_cast<uint8_t>((params>>12)&15);
    const uint8_t groupCount=static_cast<uint8_t>((params>>8)&15);
    const uint8_t memberIndex=static_cast<uint8_t>((params>>4)&15);
    const uint8_t memberThreshold=static_cast<uint8_t>(params&15);

    if (groupCount<groupThreshold)
    {
        return slip39Error(Slip39Error::INVALID_GROUP_PARAMETERS);
    }

    const size_t totalBits=RadixBits*valueWords;
    const size_t valueBytes=(totalBits-paddingLen)/8;
    Bytes value;
    value.resize(valueBytes);
    std::memset(value.data(),0,valueBytes);
    for (size_t s=0;s<totalBits;s++)
    {
        const uint16_t w=data[IdExpLengthWords+2+s/RadixBits];
        const unsigned bit=(w>>(RadixBits-1-(s%RadixBits)))&1;
        if (s<paddingLen)
        {
            if (bit)
            {
                return slip39Error(Slip39Error::INVALID_PADDING);
            }
        }
        else if (bit)
        {
            const size_t v=s-paddingLen;
            u8(value)[v/8]|=static_cast<uint8_t>(1u<<(7-(v%8)));
        }
    }

    share.identifier=identifier;
    share.extendable=extendable;
    share.iterationExponent=exponent;
    share.groupIndex=groupIndex;
    share.groupThreshold=static_cast<uint8_t>(groupThreshold+1);
    share.groupCount=static_cast<uint8_t>(groupCount+1);
    share.memberIndex=memberIndex;
    share.memberThreshold=static_cast<uint8_t>(memberThreshold+1);
    share.value=std::move(value);
    return common::Error();
}

//---------------------------------------------------------------
common::Error encodeMnemonic(const Share& share, std::string& mnemonic)
{
    if (share.identifier>MaxIdentifier
        || share.iterationExponent>MaxIterationExponent
        || share.groupIndex>15
        || share.groupThreshold<1 || share.groupThreshold>16
        || share.groupCount<1 || share.groupCount>16
        || share.memberIndex>15
        || share.memberThreshold<1 || share.memberThreshold>16
        || share.value.size()==0
        )
    {
        return slip39Error(Slip39Error::INVALID_PARAMETERS);
    }

    std::vector<uint16_t> data;

    const uint32_t idExp=(static_cast<uint32_t>(share.identifier)<<5)
                           |(static_cast<uint32_t>(share.extendable?1:0)<<4)
                           |share.iterationExponent;
    data.push_back(static_cast<uint16_t>((idExp>>RadixBits)&1023));
    data.push_back(static_cast<uint16_t>(idExp&1023));

    const uint32_t params=(static_cast<uint32_t>(share.groupIndex)<<16)
                            |(static_cast<uint32_t>(share.groupThreshold-1)<<12)
                            |(static_cast<uint32_t>(share.groupCount-1)<<8)
                            |(static_cast<uint32_t>(share.memberIndex)<<4)
                            |static_cast<uint32_t>(share.memberThreshold-1);
    data.push_back(static_cast<uint16_t>((params>>RadixBits)&1023));
    data.push_back(static_cast<uint16_t>(params&1023));

    const size_t valueBits=share.value.size()*8;
    const size_t valueWords=(valueBits+RadixBits-1)/RadixBits;
    const size_t leadingZeros=valueWords*RadixBits-valueBits;
    for (size_t k=0;k<valueWords;k++)
    {
        uint16_t w=0;
        for (size_t b=0;b<RadixBits;b++)
        {
            const size_t s=k*RadixBits+b;
            unsigned bit=0;
            if (s>=leadingZeros)
            {
                const size_t v=s-leadingZeros;
                bit=(u8(share.value)[v/8]>>(7-(v%8)))&1;
            }
            w=static_cast<uint16_t>((w<<1)|bit);
        }
        data.push_back(w);
    }

    uint16_t checksum[ChecksumLengthWords];
    createChecksum(data,share.extendable,checksum);
    for (size_t i=0;i<ChecksumLengthWords;i++)
    {
        data.push_back(checksum[i]);
    }

    mnemonic.clear();
    for (size_t i=0;i<data.size();i++)
    {
        if (i!=0)
        {
            mnemonic.push_back(' ');
        }
        mnemonic.append(detail::WordList[data[i]]);
    }
    return common::Error();
}

/********************** generate and combine **************************/

//---------------------------------------------------------------
common::Error generate(
        CryptPlugin* plugin,
        const char* secret,
        size_t secretSize,
        size_t memberThreshold,
        size_t memberCount,
        lib::string_view passphrase,
        std::vector<Share>& shares,
        bool extendable,
        uint8_t iterationExponent
    )
{
    if (plugin==nullptr
        || secret==nullptr
        || secretSize<MinSecretBytes
        || secretSize>MaxSecretBytes
        || secretSize%2!=0
        || iterationExponent>MaxIterationExponent
        || memberThreshold<1
        || memberThreshold>memberCount
        || memberCount>MaxMemberCount
        || (memberThreshold==1 && memberCount>1)
        )
    {
        return slip39Error(Slip39Error::INVALID_PARAMETERS);
    }
    if (!isPrintableAscii(passphrase))
    {
        return slip39Error(Slip39Error::INVALID_PASSPHRASE);
    }

    Bytes idBytes;
    auto ec=randomBytes(plugin,2,idBytes);
    if (ec)
    {
        return ec;
    }
    const uint16_t identifier=static_cast<uint16_t>(((static_cast<uint16_t>(u8(idBytes)[0])<<8)|u8(idBytes)[1])&MaxIdentifier);

    const Bytes masterSecret(secret,secretSize);
    Bytes encrypted;
    ec=feistel(plugin,masterSecret,passphrase,iterationExponent,identifier,extendable,true,encrypted);
    if (ec)
    {
        return ec;
    }

    // one group with threshold 1: the group secret is the encrypted master secret
    std::vector<RawShare> raw;
    ec=splitSecret(plugin,memberThreshold,memberCount,encrypted,raw);
    if (ec)
    {
        return ec;
    }

    std::vector<Share> result;
    for (auto& r:raw)
    {
        Share share;
        share.identifier=identifier;
        share.extendable=extendable;
        share.iterationExponent=iterationExponent;
        share.groupIndex=0;
        share.groupThreshold=1;
        share.groupCount=1;
        share.memberIndex=r.x;
        share.memberThreshold=static_cast<uint8_t>(memberThreshold);
        share.value=std::move(r.data);
        result.push_back(std::move(share));
    }
    shares=std::move(result);
    return common::Error();
}

//---------------------------------------------------------------
common::Error combine(
        CryptPlugin* plugin,
        const std::vector<Share>& shares,
        lib::string_view passphrase,
        common::MemoryLockedArray& masterSecret
    )
{
    if (plugin==nullptr)
    {
        return slip39Error(Slip39Error::INVALID_PARAMETERS);
    }
    if (shares.empty())
    {
        return slip39Error(Slip39Error::NO_SHARES);
    }

    // classify shares by groups, a share given twice counts once
    std::map<uint8_t,std::vector<const Share*>> groups;
    for (const auto& share:shares)
    {
        if (!sameCommon(shares.front(),share))
        {
            // the reference finds a mismatch of the group parameters first when the shares are in the same group,
            // both cases are the same error here
            return slip39Error(Slip39Error::SHARES_MISMATCH);
        }
        auto& group=groups[share.groupIndex];
        if (!group.empty() && !sameGroup(*group.front(),share))
        {
            return slip39Error(Slip39Error::SHARES_MISMATCH);
        }
        bool duplicate=false;
        for (const auto* other:group)
        {
            if (*other==share)
            {
                duplicate=true;
                break;
            }
        }
        if (!duplicate)
        {
            group.push_back(&share);
        }
    }

    const auto& first=shares.front();
    if (groups.size()<first.groupThreshold)
    {
        return slip39Error(Slip39Error::INSUFFICIENT_GROUPS);
    }
    if (groups.size()!=first.groupThreshold)
    {
        return slip39Error(Slip39Error::WRONG_GROUP_COUNT);
    }

    for (const auto& group:groups)
    {
        if (group.second.size()!=group.second.front()->memberThreshold)
        {
            return slip39Error(Slip39Error::WRONG_SHARE_COUNT);
        }
    }

    std::vector<RawShare> groupShares;
    for (const auto& group:groups)
    {
        std::vector<RawShare> raw;
        for (const auto* share:group.second)
        {
            RawShare r;
            r.x=share->memberIndex;
            r.data=share->value;
            raw.push_back(std::move(r));
        }

        RawShare groupShare;
        groupShare.x=group.first;
        auto ec=recoverSecret(plugin,group.second.front()->memberThreshold,raw,groupShare.data);
        if (ec)
        {
            return ec;
        }
        groupShares.push_back(std::move(groupShare));
    }

    Bytes encrypted;
    auto ec=recoverSecret(plugin,first.groupThreshold,groupShares,encrypted);
    if (ec)
    {
        return ec;
    }

    Bytes result;
    ec=feistel(plugin,encrypted,passphrase,first.iterationExponent,first.identifier,first.extendable,false,result);
    if (ec)
    {
        return ec;
    }
    masterSecret=std::move(result);
    return common::Error();
}

//---------------------------------------------------------------
common::Error combineMnemonics(
        CryptPlugin* plugin,
        const std::vector<std::string>& mnemonics,
        lib::string_view passphrase,
        common::MemoryLockedArray& masterSecret
    )
{
    if (mnemonics.empty())
    {
        return slip39Error(Slip39Error::NO_SHARES);
    }

    std::vector<Share> shares;
    for (const auto& mnemonic:mnemonics)
    {
        Share share;
        auto ec=decodeMnemonic(mnemonic,share);
        if (ec)
        {
            return ec;
        }
        shares.push_back(std::move(share));
    }
    return combine(plugin,shares,passphrase,masterSecret);
}

} // namespace slip39

HATN_CRYPT_NAMESPACE_END
