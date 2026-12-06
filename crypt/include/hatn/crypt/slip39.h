/*
    Copyright (c) 2020 - current, Evgeny Sidorov (decfile.com), All rights reserved.

    Distributed under the Boost Software License, Version 1.0. (See accompanying
    file LICENSE or copy at http://www.boost.org/LICENSE_1_0.txt)

*/

/****************************************************************************/
/** @file crypt/slip39.h
  *
  *   SLIP-39: Shamir's secret sharing of a master secret with mnemonic shares.
  *
  *   Follows https://github.com/satoshilabs/slips/blob/master/slip-0039.md and the reference
  *   implementation https://github.com/trezor/python-shamir-mnemonic (checked against its vectors.json).
  *
  *   Decoding and combining validate like the reference, including several groups. Generation makes
  *   one group of member shares (group threshold 1), which is what account recovery needs.
  *
  *   The round function of the Feistel cipher uses the PBKDF2 of the crypt plugin, so a plugin must
  *   implement PBKDF2 with SHA-256, HMAC with SHA-256, AES-256-CBC (only as the key size holder of the PBKDF)
  *   and the random generator.
  *
  *   This header is deliberately light and is not included by other headers of the crypt module.
  */

/****************************************************************************/

#ifndef HATNCRYPTSLIP39_H
#define HATNCRYPTSLIP39_H

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include <hatn/common/error.h>
#include <hatn/common/errorcodes.h>
#include <hatn/common/stdwrappers.h>
#include <hatn/common/memorylockeddata.h>

#include <hatn/crypt/crypt.h>

#define HATN_SLIP39_ERRORS(Do) \
    Do(Slip39Error,OK,_TR("OK")) \
    Do(Slip39Error,INVALID_WORD,_TR("word is not in the SLIP-39 word list","crypt")) \
    Do(Slip39Error,INVALID_LENGTH,_TR("invalid length of the mnemonic","crypt")) \
    Do(Slip39Error,INVALID_CHECKSUM,_TR("invalid checksum of the mnemonic","crypt")) \
    Do(Slip39Error,INVALID_PADDING,_TR("invalid padding of the mnemonic","crypt")) \
    Do(Slip39Error,INVALID_GROUP_PARAMETERS,_TR("group threshold is greater than the group count","crypt")) \
    Do(Slip39Error,SHARES_MISMATCH,_TR("the shares do not belong to the same split","crypt")) \
    Do(Slip39Error,DUPLICATE_INDEX,_TR("share indices must be unique","crypt")) \
    Do(Slip39Error,WRONG_VALUE_LENGTH,_TR("all share values must have the same length","crypt")) \
    Do(Slip39Error,NO_SHARES,_TR("the set of shares is empty","crypt")) \
    Do(Slip39Error,INSUFFICIENT_GROUPS,_TR("insufficient number of groups","crypt")) \
    Do(Slip39Error,WRONG_GROUP_COUNT,_TR("wrong number of groups","crypt")) \
    Do(Slip39Error,WRONG_SHARE_COUNT,_TR("wrong number of shares in a group","crypt")) \
    Do(Slip39Error,DIGEST_MISMATCH,_TR("invalid digest of the shared secret","crypt")) \
    Do(Slip39Error,INVALID_PARAMETERS,_TR("invalid parameters","crypt")) \
    Do(Slip39Error,INVALID_PASSPHRASE,_TR("the passphrase must contain only printable ASCII characters","crypt")) \

HATN_CRYPT_NAMESPACE_BEGIN

class CryptPlugin;

namespace slip39 {

//! Error codes of SLIP-39.
enum class Slip39Error : int
{
    HATN_SLIP39_ERRORS(HATN_ERROR_CODE)
};

//! Error codes as strings.
constexpr const char* const Slip39ErrorStrings[] = {
    HATN_SLIP39_ERRORS(HATN_ERROR_STR)
};

//! Error code to string.
inline const char* slip39ErrorString(Slip39Error code)
{
    return errorString(code,Slip39ErrorStrings);
}

//! SLIP-39 error category.
class HATN_CRYPT_EXPORT Slip39ErrorCategory : public common::ErrorCategory
{
    public:

        //! Name of the category
        virtual const char *name() const noexcept override
        {
            return "hatn.crypt.slip39";
        }

        //! Get description for the code
        virtual std::string message(int code) const override;

        //! Get string representation of the code.
        virtual const char* codeString(int code) const override;

        //! Get category
        static Slip39ErrorCategory& getCategory() noexcept;
};

//! Create SLIP-39 Error object from error code
inline common::Error slip39Error(Slip39Error code) noexcept
{
    return common::Error(code,&Slip39ErrorCategory::getCategory());
}

constexpr const size_t MaxMemberCount=16;
constexpr const size_t MinSecretBytes=16;
constexpr const size_t MaxSecretBytes=64;
constexpr const uint8_t MaxIterationExponent=15;
constexpr const uint16_t MaxIdentifier=0x7FFF;

//! One mnemonic share and its metadata.
struct Share
{
    uint16_t identifier=0;          //!< 15 random bits that tie the shares of one split together
    bool extendable=true;           //!< Extendable backup flag
    uint8_t iterationExponent=0;    //!< PBKDF2 iteration exponent, 0..15
    uint8_t groupIndex=0;           //!< 0..15
    uint8_t groupThreshold=1;       //!< 1..16
    uint8_t groupCount=1;           //!< 1..16
    uint8_t memberIndex=0;          //!< 0..15
    uint8_t memberThreshold=1;      //!< 1..16
    common::MemoryLockedArray value;    //!< Share value as SLIP-39 defines it (16 bytes for a 128-bit secret)

    bool operator==(const Share& other) const noexcept
    {
        return identifier==other.identifier
               && extendable==other.extendable
               && iterationExponent==other.iterationExponent
               && groupIndex==other.groupIndex
               && groupThreshold==other.groupThreshold
               && groupCount==other.groupCount
               && memberIndex==other.memberIndex
               && memberThreshold==other.memberThreshold
               && value.size()==other.value.size()
               && (value.size()==0 || ::memcmp(value.data(),other.value.data(),value.size())==0);
    }
};

//! Number of words in the word list (1024).
HATN_CRYPT_EXPORT size_t wordCount() noexcept;

//! Word of the list by its index, nullptr when the index is out of range.
HATN_CRYPT_EXPORT const char* word(size_t index) noexcept;

//! Index of a word in the list, the comparison ignores the case of ASCII letters; -1 if the word is not in the list.
HATN_CRYPT_EXPORT int wordIndex(lib::string_view word) noexcept;

/**
 * @brief Decode one share mnemonic.
 * @param mnemonic Words separated by white space, any case.
 * @param share Decoded share.
 * @return Slip39Error::INVALID_WORD, INVALID_LENGTH, INVALID_CHECKSUM, INVALID_GROUP_PARAMETERS or INVALID_PADDING.
 */
HATN_CRYPT_EXPORT common::Error decodeMnemonic(lib::string_view mnemonic, Share& share);

/**
 * @brief Encode a share to its mnemonic: words separated by single spaces.
 * @return Slip39Error::INVALID_PARAMETERS if a field is out of range.
 */
HATN_CRYPT_EXPORT common::Error encodeMnemonic(const Share& share, std::string& mnemonic);

/**
 * @brief Split a master secret into one group of member shares.
 * @param plugin Crypt plugin.
 * @param secret Master secret, 16..64 bytes, an even number of bytes.
 * @param secretSize Size of the master secret.
 * @param memberThreshold Number of shares needed to combine, 1..memberCount. With a threshold of 1 only one share
 *                        is allowed (the standard does not allow several shares with threshold 1).
 * @param memberCount Number of shares, 1..16.
 * @param passphrase Printable ASCII, may be empty.
 * @param shares Created shares in the order of member indices; filled only on success.
 * @param extendable Extendable backup flag.
 * @param iterationExponent PBKDF2 iterations = (10000 << exponent) / 4 per Feistel round, 0..15.
 */
HATN_CRYPT_EXPORT common::Error generate(
        CryptPlugin* plugin,
        const char* secret,
        size_t secretSize,
        size_t memberThreshold,
        size_t memberCount,
        lib::string_view passphrase,
        std::vector<Share>& shares,
        bool extendable=true,
        uint8_t iterationExponent=1
    );

/**
 * @brief Combine shares into the master secret.
 *
 * As in the reference implementation, exactly the member threshold of shares must be given for each group
 * (identical shares given twice count once).
 *
 * A wrong passphrase gives a different secret, SLIP-39 cannot tell.
 */
HATN_CRYPT_EXPORT common::Error combine(
        CryptPlugin* plugin,
        const std::vector<Share>& shares,
        lib::string_view passphrase,
        common::MemoryLockedArray& masterSecret
    );

//! Decode mnemonics and combine them.
HATN_CRYPT_EXPORT common::Error combineMnemonics(
        CryptPlugin* plugin,
        const std::vector<std::string>& mnemonics,
        lib::string_view passphrase,
        common::MemoryLockedArray& masterSecret
    );

} // namespace slip39

HATN_CRYPT_NAMESPACE_END

#endif // HATNCRYPTSLIP39_H
