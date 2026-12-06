/*
    Copyright (c) 2020 - current, Evgeny Sidorov (decfile.com), All rights reserved.

    Distributed under the Boost Software License, Version 1.0. (See accompanying
    file LICENSE or copy at http://www.boost.org/LICENSE_1_0.txt)

*/

/****************************************************************************/

/*
 * SLIP-39 tests.
 *
 * assets/slip39-vectors.json is vectors.json of https://github.com/trezor/python-shamir-mnemonic (MIT) with the
 * 45 official test vectors of SLIP-0039: [description, mnemonics, master secret in hex (empty when the set of
 * mnemonics must be rejected), BIP-32 master key (not used here)]. The passphrase of the vectors is "TREZOR".
 */

#include <algorithm>
#include <cctype>
#include <functional>
#include <map>
#include <set>

#include <boost/filesystem.hpp>
#include <boost/test/unit_test.hpp>

#include <rapidjson/document.h>

#include <hatn_test_config.h>

#include <hatn/common/bytearray.h>
#include <hatn/common/format.h>

#include <hatn/test/multithreadfixture.h>

#include <hatn/crypt/cryptplugin.h>
#include <hatn/crypt/slip39.h>

#include "initcryptplugin.h"

namespace hatn {

using namespace common;
using namespace crypt;

namespace test {

namespace
{

using slip39::Slip39Error;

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

std::string toHex(const MemoryLockedArray& a)
{
    return toHex(a.data(),a.size());
}

std::vector<std::string> splitWords(const std::string& mnemonic)
{
    std::vector<std::string> words;
    size_t pos=0;
    while (pos<mnemonic.size())
    {
        auto end=mnemonic.find(' ',pos);
        if (end==std::string::npos)
        {
            end=mnemonic.size();
        }
        if (end>pos)
        {
            words.push_back(mnemonic.substr(pos,end-pos));
        }
        pos=end+1;
    }
    return words;
}

std::string joinWords(const std::vector<std::string>& words)
{
    std::string result;
    for (size_t i=0;i<words.size();i++)
    {
        if (i!=0)
        {
            result.push_back(' ');
        }
        result+=words[i];
    }
    return result;
}

bool isError(const Error& ec, Slip39Error code)
{
    return ec.is(code,slip39::Slip39ErrorCategory::getCategory());
}

//! The error that the reference implementation gives for the invalid vectors, by the number of the vector.
Slip39Error expectedError(int number)
{
    // vectors 1-19 are of 128 bits, 20-38 are the same cases of 256 bits
    int n=number;
    if (n>=20 && n<=38)
    {
        n-=19;
    }
    switch (n)
    {
        case 2: return Slip39Error::INVALID_CHECKSUM;
        case 3: return Slip39Error::INVALID_PADDING;
        case 5: return Slip39Error::WRONG_SHARE_COUNT;
        case 6: return Slip39Error::SHARES_MISMATCH;
        case 7: return Slip39Error::SHARES_MISMATCH;
        case 8: return Slip39Error::SHARES_MISMATCH;
        case 9: return Slip39Error::SHARES_MISMATCH;
        case 10: return Slip39Error::INVALID_GROUP_PARAMETERS;
        case 11: return Slip39Error::DUPLICATE_INDEX;
        case 12: return Slip39Error::SHARES_MISMATCH;
        case 13: return Slip39Error::DIGEST_MISMATCH;
        case 14: return Slip39Error::INSUFFICIENT_GROUPS;
        case 15: return Slip39Error::INSUFFICIENT_GROUPS;
        case 16: return Slip39Error::WRONG_SHARE_COUNT;
        default:
            break;
    }
    if (number==39 || number==40)
    {
        return Slip39Error::INVALID_LENGTH;
    }
    return Slip39Error::OK;
}

bool loadJson(const std::string& path, rapidjson::Document& doc)
{
    ByteArray b;
    auto ec=b.loadFromFile(path);
    if (ec)
    {
        BOOST_TEST_MESSAGE(fmt::format("Failed to load {}",path));
        return false;
    }
    doc.Parse(b.c_str());
    return !doc.HasParseError();
}

void checkOfficialVectors(std::shared_ptr<CryptPlugin>& plugin)
{
    std::string path=fmt::format("{}/slip39-vectors.json",PluginList::assetsPath("crypt"));
    rapidjson::Document doc;
    HATN_REQUIRE(loadJson(path,doc));
    HATN_REQUIRE(doc.IsArray());
    BOOST_CHECK_EQUAL(doc.Size(),45u);

    size_t validCount=0;
    size_t invalidCount=0;
    for (rapidjson::SizeType k=0;k<doc.Size();k++)
    {
        const auto& item=doc[k];
        HATN_REQUIRE(item.IsArray());
        HATN_REQUIRE(item.Size()>=3);

        std::string description=item[0].GetString();
        const int number=std::stoi(description);
        std::string expectedSecret=item[2].GetString();

        std::vector<std::string> mnemonics;
        for (rapidjson::SizeType i=0;i<item[1].Size();i++)
        {
            mnemonics.emplace_back(item[1][i].GetString());
        }

        MemoryLockedArray secret;
        auto ec=slip39::combineMnemonics(plugin.get(),mnemonics,"TREZOR",secret);
        if (expectedSecret.empty())
        {
            ++invalidCount;
            BOOST_CHECK_MESSAGE(ec,description+": the mnemonics must be rejected");
            auto code=expectedError(number);
            BOOST_REQUIRE_MESSAGE(code!=Slip39Error::OK,description+": no expected error in the test");
            BOOST_CHECK_MESSAGE(isError(ec,code),description+": wrong error: "+ec.message());
        }
        else
        {
            ++validCount;
            BOOST_CHECK_MESSAGE(!ec,description+": "+ec.message());
            if (!ec)
            {
                BOOST_CHECK_MESSAGE(toHex(secret)==expectedSecret,description+": wrong master secret "+toHex(secret));
            }

            // every mnemonic decodes and encodes back to itself
            for (const auto& mnemonic:mnemonics)
            {
                slip39::Share share;
                ec=slip39::decodeMnemonic(mnemonic,share);
                BOOST_CHECK_MESSAGE(!ec,description+": "+ec.message());
                if (!ec)
                {
                    std::string again;
                    ec=slip39::encodeMnemonic(share,again);
                    BOOST_CHECK(!ec);
                    BOOST_CHECK_EQUAL(again,mnemonic);
                }
            }

            // a wrong passphrase decrypts to something else
            if (!ec)
            {
                MemoryLockedArray other;
                auto ec1=slip39::combineMnemonics(plugin.get(),mnemonics,"trezor",other);
                BOOST_CHECK(!ec1);
                BOOST_CHECK_MESSAGE(toHex(other)!=expectedSecret,description+": the passphrase has no effect");
            }
        }
    }
    BOOST_CHECK_EQUAL(validCount,15u);
    BOOST_CHECK_EQUAL(invalidCount,30u);
}

void checkFlagsOfVectors()
{
    // the vectors 4 and 43 are 2-of-3 of the same size, without and with the extendable flag
    std::string path=fmt::format("{}/slip39-vectors.json",PluginList::assetsPath("crypt"));
    rapidjson::Document doc;
    HATN_REQUIRE(loadJson(path,doc));
    HATN_REQUIRE(doc.IsArray());
    for (rapidjson::SizeType k=0;k<doc.Size();k++)
    {
        std::string description=doc[k][0].GetString();
        int number=std::stoi(description);
        if (number!=4 && number!=43)
        {
            continue;
        }
        slip39::Share share;
        auto ec=slip39::decodeMnemonic(doc[k][1][0].GetString(),share);
        BOOST_REQUIRE(!ec);
        BOOST_CHECK_EQUAL(share.extendable,number==43);
        BOOST_CHECK_EQUAL(static_cast<int>(share.groupCount),1);
        BOOST_CHECK_EQUAL(static_cast<int>(share.groupThreshold),1);
        BOOST_CHECK_EQUAL(static_cast<int>(share.memberThreshold),2);
        BOOST_CHECK_EQUAL(share.value.size(),16u);
    }
}

void checkWordErrorDetection()
{
    // vector 4: any substitution of one or of three words must break the checksum (RS1024 detects up to 3 errors)
    std::string path=fmt::format("{}/slip39-vectors.json",PluginList::assetsPath("crypt"));
    rapidjson::Document doc;
    HATN_REQUIRE(loadJson(path,doc));
    std::string mnemonic;
    for (rapidjson::SizeType k=0;k<doc.Size();k++)
    {
        if (std::stoi(doc[k][0].GetString())==4)
        {
            mnemonic=doc[k][1][0].GetString();
        }
    }
    HATN_REQUIRE(!mnemonic.empty());

    auto words=splitWords(mnemonic);
    BOOST_CHECK_EQUAL(words.size(),20u);

    slip39::Share original;
    BOOST_REQUIRE(!slip39::decodeMnemonic(mnemonic,original));

    for (size_t pos=0;pos<words.size();pos++)
    {
        auto changed=words;
        int index=slip39::wordIndex(words[pos]);
        BOOST_REQUIRE_GE(index,0);
        changed[pos]=slip39::word(static_cast<size_t>((index+1)%1024));
        slip39::Share share;
        auto ec=slip39::decodeMnemonic(joinWords(changed),share);
        BOOST_CHECK_MESSAGE(isError(ec,Slip39Error::INVALID_CHECKSUM),fmt::format("word {} changed: {}",pos,ec.message()));
    }

    for (size_t pos=0;pos+2<words.size();pos+=3)
    {
        auto changed=words;
        for (size_t d=0;d<3;d++)
        {
            int index=slip39::wordIndex(words[pos+d]);
            changed[pos+d]=slip39::word(static_cast<size_t>((index+7+static_cast<int>(d))%1024));
        }
        slip39::Share share;
        auto ec=slip39::decodeMnemonic(joinWords(changed),share);
        BOOST_CHECK_MESSAGE(isError(ec,Slip39Error::INVALID_CHECKSUM),fmt::format("3 words from {} changed: {}",pos,ec.message()));
    }

    // two swapped words
    {
        auto changed=words;
        std::swap(changed[4],changed[9]);
        slip39::Share share;
        auto ec=slip39::decodeMnemonic(joinWords(changed),share);
        BOOST_CHECK(isError(ec,Slip39Error::INVALID_CHECKSUM));
    }

    // case and white space do not matter
    {
        std::string messy="  ";
        for (size_t i=0;i<words.size();i++)
        {
            std::string w=words[i];
            if (i%2==0)
            {
                for (auto& c:w)
                {
                    c=static_cast<char>(::toupper(c));
                }
            }
            messy+=w;
            messy+=(i%3==0)?"\n":(i%3==1?" \t ":"  ");
        }
        slip39::Share share;
        auto ec=slip39::decodeMnemonic(messy,share);
        BOOST_REQUIRE(!ec);
        BOOST_CHECK(share==original);
    }

    // an unknown word, a word cut to 3 letters (no word is shorter than 4), an empty string
    {
        auto changed=words;
        changed[3]="bogus";
        slip39::Share share;
        BOOST_CHECK(isError(slip39::decodeMnemonic(joinWords(changed),share),Slip39Error::INVALID_WORD));

        changed=words;
        changed[3]=words[3].substr(0,3);
        BOOST_CHECK(isError(slip39::decodeMnemonic(joinWords(changed),share),Slip39Error::INVALID_WORD));

        BOOST_CHECK(isError(slip39::decodeMnemonic("",share),Slip39Error::INVALID_LENGTH));
        BOOST_CHECK(isError(slip39::decodeMnemonic("   ",share),Slip39Error::INVALID_LENGTH));

        changed=words;
        changed.resize(19);
        BOOST_CHECK(isError(slip39::decodeMnemonic(joinWords(changed),share),Slip39Error::INVALID_LENGTH));
    }
}

void checkGenerate(std::shared_ptr<CryptPlugin>& plugin)
{
    struct Case
    {
        size_t secretSize;
        size_t threshold;
        size_t count;
        bool extendable;
        uint8_t exponent;
        const char* passphrase;
        size_t words;
    };
    const Case cases[]={
        {16,2,3,true,1,"",20},       // what account recovery uses
        {16,2,3,false,1,"",20},
        {16,2,3,true,0,"abc",20},
        {16,3,5,false,2,"a b",20},
        {16,2,2,true,0,"",20},
        {16,1,1,true,1,"",20},
        {16,4,7,true,0,"",20},
        {32,2,3,true,1,"",33},
        {32,3,3,false,0,"x",33},
        {20,2,3,true,0,"",23},
        {24,2,3,false,0,"",27},    // 192 bits: padding of 8 bits
        {64,2,3,true,0,"",59}
    };

    int caseNumber=0;
    for (const auto& c:cases)
    {
        ++caseNumber;
        std::string msg=fmt::format("case {}: {} bytes, {}-of-{}, extendable {}, exponent {}",
                                    caseNumber,c.secretSize,c.threshold,c.count,c.extendable,static_cast<int>(c.exponent));
        BOOST_TEST_MESSAGE(msg);

        std::string secret;
        secret.resize(c.secretSize);
        auto ec=plugin->randBytes(&secret[0],secret.size());
        BOOST_REQUIRE(!ec);

        std::vector<slip39::Share> shares;
        ec=slip39::generate(plugin.get(),secret.data(),secret.size(),c.threshold,c.count,c.passphrase,shares,c.extendable,c.exponent);
        BOOST_REQUIRE_MESSAGE(!ec,msg+": "+ec.message());
        BOOST_REQUIRE_EQUAL(shares.size(),c.count);

        std::set<std::string> mnemonicSet;
        for (size_t i=0;i<shares.size();i++)
        {
            const auto& share=shares[i];
            BOOST_CHECK_EQUAL(share.identifier,shares[0].identifier);
            BOOST_CHECK_LE(share.identifier,0x7FFF);
            BOOST_CHECK_EQUAL(share.extendable,c.extendable);
            BOOST_CHECK_EQUAL(static_cast<int>(share.iterationExponent),static_cast<int>(c.exponent));
            BOOST_CHECK_EQUAL(static_cast<int>(share.groupIndex),0);
            BOOST_CHECK_EQUAL(static_cast<int>(share.groupThreshold),1);
            BOOST_CHECK_EQUAL(static_cast<int>(share.groupCount),1);
            BOOST_CHECK_EQUAL(static_cast<int>(share.memberIndex),static_cast<int>(i));
            BOOST_CHECK_EQUAL(static_cast<int>(share.memberThreshold),static_cast<int>(c.threshold));
            BOOST_CHECK_EQUAL(share.value.size(),c.secretSize);

            std::string mnemonic;
            ec=slip39::encodeMnemonic(share,mnemonic);
            BOOST_REQUIRE(!ec);
            BOOST_CHECK_EQUAL(splitWords(mnemonic).size(),c.words);
            mnemonicSet.insert(mnemonic);

            slip39::Share decoded;
            ec=slip39::decodeMnemonic(mnemonic,decoded);
            BOOST_REQUIRE(!ec);
            BOOST_CHECK(decoded==share);
        }
        if (c.threshold>1)
        {
            // the shares differ and none of them is the secret
            BOOST_CHECK_EQUAL(mnemonicSet.size(),c.count);
            for (const auto& share:shares)
            {
                BOOST_CHECK(toHex(share.value)!=toHex(secret.data(),secret.size()));
            }
        }

        // every subset of the threshold size gives the secret
        std::vector<size_t> pick(c.threshold);
        std::function<void(size_t,size_t)> walk=[&](size_t start, size_t depth)
        {
            if (depth==c.threshold)
            {
                std::vector<slip39::Share> subset;
                for (auto i:pick)
                {
                    subset.push_back(shares[i]);
                }
                MemoryLockedArray combined;
                auto ec1=slip39::combine(plugin.get(),subset,c.passphrase,combined);
                BOOST_CHECK_MESSAGE(!ec1,msg+": "+ec1.message());
                if (!ec1)
                {
                    BOOST_CHECK_EQUAL(toHex(combined),toHex(secret.data(),secret.size()));
                }

                // a share given twice counts once
                if (c.threshold>1)
                {
                    auto twice=subset;
                    twice.push_back(subset.front());
                    MemoryLockedArray combined2;
                    ec1=slip39::combine(plugin.get(),twice,c.passphrase,combined2);
                    BOOST_CHECK_MESSAGE(!ec1,msg+": duplicate "+ec1.message());
                    if (!ec1)
                    {
                        BOOST_CHECK_EQUAL(toHex(combined2),toHex(secret.data(),secret.size()));
                    }
                }
                return;
            }
            for (size_t i=start;i<c.count;i++)
            {
                pick[depth]=i;
                walk(i+1,depth+1);
            }
        };
        walk(0,0);

        // one share too few, one too many
        if (c.threshold>1)
        {
            std::vector<slip39::Share> fewer(shares.begin(),shares.begin()+static_cast<long>(c.threshold-1));
            MemoryLockedArray combined;
            ec=slip39::combine(plugin.get(),fewer,c.passphrase,combined);
            BOOST_CHECK(isError(ec,Slip39Error::WRONG_SHARE_COUNT));
        }
        if (c.count>c.threshold)
        {
            std::vector<slip39::Share> more(shares.begin(),shares.begin()+static_cast<long>(c.threshold+1));
            MemoryLockedArray combined;
            ec=slip39::combine(plugin.get(),more,c.passphrase,combined);
            BOOST_CHECK(isError(ec,Slip39Error::WRONG_SHARE_COUNT));
        }

        // wrong passphrase gives another secret
        {
            std::vector<slip39::Share> subset(shares.begin(),shares.begin()+static_cast<long>(c.threshold));
            MemoryLockedArray combined;
            ec=slip39::combine(plugin.get(),subset,std::string(c.passphrase)+"z",combined);
            BOOST_CHECK(!ec);
            BOOST_CHECK(toHex(combined)!=toHex(secret.data(),secret.size()));
        }

        // a share of another split does not combine
        if (c.threshold>1)
        {
            std::vector<slip39::Share> others;
            ec=slip39::generate(plugin.get(),secret.data(),secret.size(),c.threshold,c.count,c.passphrase,others,c.extendable,c.exponent);
            BOOST_REQUIRE(!ec);
            std::vector<slip39::Share> mixed(shares.begin(),shares.begin()+static_cast<long>(c.threshold));
            mixed.back()=others[c.threshold-1];
            if (mixed.back().identifier==shares[0].identifier)
            {
                mixed.back().identifier=static_cast<uint16_t>((mixed.back().identifier+1)&0x7FFF);
            }
            MemoryLockedArray combined;
            ec=slip39::combine(plugin.get(),mixed,c.passphrase,combined);
            BOOST_CHECK(isError(ec,Slip39Error::SHARES_MISMATCH));

            // same identifier, values of different splits: the digest does not match
            mixed.back()=others[c.threshold-1];
            mixed.back().identifier=shares[0].identifier;
            ec=slip39::combine(plugin.get(),mixed,c.passphrase,combined);
            BOOST_CHECK_MESSAGE(isError(ec,Slip39Error::DIGEST_MISMATCH),msg+": "+ec.message());

            // values of different lengths
            std::vector<slip39::Share> longer(shares.begin(),shares.begin()+static_cast<long>(c.threshold));
            longer[0].value.resize(longer[0].value.size()+2);
            ec=slip39::combine(plugin.get(),longer,c.passphrase,combined);
            BOOST_CHECK(isError(ec,Slip39Error::WRONG_VALUE_LENGTH));

            // a changed byte of a value
            std::vector<slip39::Share> damaged(shares.begin(),shares.begin()+static_cast<long>(c.threshold));
            damaged[0].value.data()[3]^=0x10;
            ec=slip39::combine(plugin.get(),damaged,c.passphrase,combined);
            BOOST_CHECK(isError(ec,Slip39Error::DIGEST_MISMATCH));
        }

        // two splits of one secret differ
        {
            std::vector<slip39::Share> again;
            ec=slip39::generate(plugin.get(),secret.data(),secret.size(),c.threshold,c.count,c.passphrase,again,c.extendable,c.exponent);
            BOOST_REQUIRE(!ec);
            std::string m1,m2;
            BOOST_REQUIRE(!slip39::encodeMnemonic(shares[0],m1));
            BOOST_REQUIRE(!slip39::encodeMnemonic(again[0],m2));
            BOOST_CHECK(m1!=m2);
        }
    }
}

void checkGenerateErrors(std::shared_ptr<CryptPlugin>& plugin)
{
    std::string secret(16,'\x11');
    std::vector<slip39::Share> shares;
    auto gen=[&](size_t size, size_t t, size_t n, const std::string& passphrase, uint8_t exponent)
    {
        shares.clear();
        return slip39::generate(plugin.get(),secret.data(),size,t,n,passphrase,shares,true,exponent);
    };

    BOOST_CHECK(!gen(16,2,3,"",1));
    BOOST_CHECK(!gen(16,2,16,"",1));

    BOOST_CHECK(isError(gen(14,2,3,"",1),Slip39Error::INVALID_PARAMETERS));
    BOOST_CHECK(isError(gen(0,2,3,"",1),Slip39Error::INVALID_PARAMETERS));

    std::string big(66,'\x22');
    shares.clear();
    BOOST_CHECK(isError(slip39::generate(plugin.get(),big.data(),66,2,3,"",shares),Slip39Error::INVALID_PARAMETERS));
    std::string odd(17,'\x22');
    BOOST_CHECK(isError(slip39::generate(plugin.get(),odd.data(),17,2,3,"",shares),Slip39Error::INVALID_PARAMETERS));

    BOOST_CHECK(isError(gen(16,0,3,"",1),Slip39Error::INVALID_PARAMETERS));
    BOOST_CHECK(isError(gen(16,4,3,"",1),Slip39Error::INVALID_PARAMETERS));
    BOOST_CHECK(isError(gen(16,2,17,"",1),Slip39Error::INVALID_PARAMETERS));
    BOOST_CHECK(isError(gen(16,1,2,"",1),Slip39Error::INVALID_PARAMETERS));
    BOOST_CHECK(isError(gen(16,2,3,"",16),Slip39Error::INVALID_PARAMETERS));
    BOOST_CHECK(isError(gen(16,2,3,"a\x07",1),Slip39Error::INVALID_PASSPHRASE));
    BOOST_CHECK(isError(gen(16,2,3,"\x7f",1),Slip39Error::INVALID_PASSPHRASE));
    BOOST_CHECK(isError(gen(16,2,3,"\xc3\xa9",1),Slip39Error::INVALID_PASSPHRASE));
    BOOST_CHECK(!gen(16,2,3," ~",1));
    BOOST_CHECK(isError(slip39::generate(plugin.get(),nullptr,16,2,3,"",shares),Slip39Error::INVALID_PARAMETERS));
    BOOST_CHECK(isError(slip39::generate(nullptr,secret.data(),16,2,3,"",shares),Slip39Error::INVALID_PARAMETERS));

    // a failed call leaves the output alone
    shares.clear();
    BOOST_CHECK(gen(16,0,3,"",1));
    BOOST_CHECK(shares.empty());

    // combine
    MemoryLockedArray out;
    BOOST_CHECK(isError(slip39::combine(plugin.get(),std::vector<slip39::Share>(),"",out),Slip39Error::NO_SHARES));
    BOOST_CHECK(isError(slip39::combineMnemonics(plugin.get(),std::vector<std::string>(),"",out),Slip39Error::NO_SHARES));

    // encode
    std::vector<slip39::Share> good;
    BOOST_REQUIRE(!slip39::generate(plugin.get(),secret.data(),16,2,3,"",good));
    std::string mnemonic;
    BOOST_CHECK(!slip39::encodeMnemonic(good[0],mnemonic));

    // the iteration exponent has 4 bits: every value round-trips through the words
    // (set by hand, generation with a large exponent would take minutes)
    for (uint8_t exponent=0;exponent<=15;exponent++)
    {
        auto withExponent=good[0];
        withExponent.iterationExponent=exponent;
        std::string words;
        BOOST_REQUIRE(!slip39::encodeMnemonic(withExponent,words));
        slip39::Share decoded;
        BOOST_REQUIRE(!slip39::decodeMnemonic(words,decoded));
        BOOST_CHECK_EQUAL(static_cast<int>(decoded.iterationExponent),static_cast<int>(exponent));
        BOOST_CHECK(decoded==withExponent);
    }

    auto bad=good[0];
    bad.identifier=0x8000;
    BOOST_CHECK(isError(slip39::encodeMnemonic(bad,mnemonic),Slip39Error::INVALID_PARAMETERS));
    bad=good[0];
    bad.iterationExponent=16;
    BOOST_CHECK(isError(slip39::encodeMnemonic(bad,mnemonic),Slip39Error::INVALID_PARAMETERS));
    bad=good[0];
    bad.groupIndex=16;
    BOOST_CHECK(isError(slip39::encodeMnemonic(bad,mnemonic),Slip39Error::INVALID_PARAMETERS));
    bad=good[0];
    bad.groupThreshold=0;
    BOOST_CHECK(isError(slip39::encodeMnemonic(bad,mnemonic),Slip39Error::INVALID_PARAMETERS));
    bad=good[0];
    bad.groupCount=17;
    BOOST_CHECK(isError(slip39::encodeMnemonic(bad,mnemonic),Slip39Error::INVALID_PARAMETERS));
    bad=good[0];
    bad.memberIndex=16;
    BOOST_CHECK(isError(slip39::encodeMnemonic(bad,mnemonic),Slip39Error::INVALID_PARAMETERS));
    bad=good[0];
    bad.memberThreshold=0;
    BOOST_CHECK(isError(slip39::encodeMnemonic(bad,mnemonic),Slip39Error::INVALID_PARAMETERS));
    bad=good[0];
    bad.value.clear();
    BOOST_CHECK(isError(slip39::encodeMnemonic(bad,mnemonic),Slip39Error::INVALID_PARAMETERS));
}

}

BOOST_FIXTURE_TEST_SUITE(TestSlip39,CryptTestFixture)

BOOST_AUTO_TEST_CASE(CheckWordList)
{
    BOOST_CHECK_EQUAL(slip39::wordCount(),1024u);
    BOOST_CHECK(slip39::word(1024)==nullptr);
    BOOST_CHECK(slip39::word(100000)==nullptr);
    BOOST_CHECK_EQUAL(std::string(slip39::word(0)),std::string("academic"));
    BOOST_CHECK_EQUAL(std::string(slip39::word(1023)),std::string("zero"));

    std::set<std::string> prefixes;
    for (size_t i=0;i<slip39::wordCount();i++)
    {
        std::string w=slip39::word(i);
        BOOST_REQUIRE_GE(w.size(),4u);
        BOOST_REQUIRE_LE(w.size(),8u);
        if (i>0)
        {
            BOOST_REQUIRE_LT(std::string(slip39::word(i-1)),w);
        }
        prefixes.insert(w.substr(0,4));

        BOOST_CHECK_EQUAL(slip39::wordIndex(w),static_cast<int>(i));
        std::string upper=w;
        for (auto& c:upper)
        {
            c=static_cast<char>(::toupper(c));
        }
        BOOST_CHECK_EQUAL(slip39::wordIndex(upper),static_cast<int>(i));
    }
    BOOST_CHECK_EQUAL(prefixes.size(),1024u);

    BOOST_CHECK_EQUAL(slip39::wordIndex(""),-1);
    BOOST_CHECK_EQUAL(slip39::wordIndex("acade"),-1);
    BOOST_CHECK_EQUAL(slip39::wordIndex("academics"),-1);
    BOOST_CHECK_EQUAL(slip39::wordIndex("zzzz"),-1);
    BOOST_CHECK_EQUAL(slip39::wordIndex("aaaa"),-1);
    BOOST_CHECK_EQUAL(slip39::wordIndex("academic "),-1);
    BOOST_CHECK_EQUAL(slip39::wordIndex("verylongword"),-1);
}

BOOST_AUTO_TEST_CASE(CheckErrorCategory)
{
    auto ec=slip39::slip39Error(Slip39Error::INVALID_CHECKSUM);
    BOOST_CHECK(ec);
    BOOST_CHECK(!ec.message().empty());
    BOOST_CHECK(isError(ec,Slip39Error::INVALID_CHECKSUM));
    BOOST_CHECK(!isError(ec,Slip39Error::INVALID_WORD));
    BOOST_CHECK(!ec.is(CryptError::GENERAL_FAIL,CryptErrorCategory::getCategory()));
}

BOOST_AUTO_TEST_CASE(CheckOfficialVectors)
{
    CryptPluginTest::instance().eachPlugin<CryptTestTraits>(
        [](std::shared_ptr<CryptPlugin>& plugin)
        {
            if (plugin->isFeatureImplemented(Crypt::Feature::PBKDF))
            {
                checkOfficialVectors(plugin);
                checkFlagsOfVectors();
                checkWordErrorDetection();
            }
        }
    );
}

BOOST_AUTO_TEST_CASE(CheckGenerate)
{
    CryptPluginTest::instance().eachPlugin<CryptTestTraits>(
        [](std::shared_ptr<CryptPlugin>& plugin)
        {
            if (plugin->isFeatureImplemented(Crypt::Feature::PBKDF))
            {
                checkGenerate(plugin);
                checkGenerateErrors(plugin);
            }
        }
    );
}

BOOST_AUTO_TEST_SUITE_END()

}
}
