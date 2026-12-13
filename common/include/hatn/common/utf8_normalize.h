/*
    Copyright (c) 2024 - current, Evgeny Sidorov (decfile.com), All rights reserved.

    {{LICENSE}}
*/

/****************************************************************************/
/*

*/
/** @file common/utf8_normalize.h
  *
  * Unicode normalization of a text that must keep its meaning.
  *
  * Unlike AbstractUtf8Proc::normalize(), which prepares a text for search (folds case and strips diacritics), this one
  * changes only the form of the characters: it is for a password or a passphrase that is typed on different devices.
  */

/****************************************************************************/

#ifndef HATNCOMMONUTF8NORMALIZE_H
#define HATNCOMMONUTF8NORMALIZE_H

#include <string>

#include <hatn/common/common.h>
#include <hatn/common/error.h>
#include <hatn/common/stdwrappers.h>

HATN_COMMON_NAMESPACE_BEGIN

/**
 * @brief NFKC normalization form of a UTF-8 text.
 * @param input Text in UTF-8; embedded zero bytes are kept.
 * @param output The normalized text; empty on an error. The buffer utf8proc returns is wiped; the caller wipes output
 *               when the text is a secret.
 * @return CommonError::INVALID_FORMAT for a text that is not valid UTF-8, CommonError::UNSUPPORTED in a build without
 *         utf8proc.
 */
HATN_COMMON_EXPORT Error utf8Nfkc(lib::string_view input, std::string& output);

HATN_COMMON_NAMESPACE_END

#endif // HATNCOMMONUTF8NORMALIZE_H
