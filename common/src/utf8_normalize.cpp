/*
    Copyright (c) 2024 - current, Evgeny Sidorov (decfile.com), All rights reserved.

    {{LICENSE}}
*/

/****************************************************************************/
/** @file common/utf8_normalize.cpp
 *
 *  Unicode normalization of a text that must keep its meaning.
 */
/****************************************************************************/

#include <tuple>

#include <hatn/common/commonerrorcodes.h>
#include <hatn/common/utf8_tokenize.h>
#include <hatn/common/utf8_normalize.h>

#ifdef HATN_USE_UTF8PROC
#include <cstdlib>
#include <utf8proc.h>
#endif

HATN_COMMON_NAMESPACE_BEGIN

//---------------------------------------------------------------

Error utf8Nfkc(lib::string_view input, std::string& output)
{
    output.clear();

#ifdef HATN_USE_UTF8PROC

    if (input.empty())
    {
        return Error{};
    }

    // NFKC: composed form of the compatibility decomposition. No case folding, no stripping of marks.
    const int flags=UTF8PROC_STABLE | UTF8PROC_COMPOSE | UTF8PROC_COMPAT;
    utf8proc_uint8_t* normalized=nullptr;
    const utf8proc_ssize_t size=utf8proc_map(
        reinterpret_cast<const utf8proc_uint8_t*>(input.data()),
        static_cast<utf8proc_ssize_t>(input.size()),
        &normalized,
        static_cast<utf8proc_option_t>(flags) // NOLINT(clang-analyzer-optin.core.EnumCastOutOfRange)
    );
    if (size<0 || normalized==nullptr)
    {
        std::free(normalized);
        return commonError(CommonError::INVALID_FORMAT);
    }

    output.assign(reinterpret_cast<const char*>(normalized),static_cast<size_t>(size));
    volatile utf8proc_uint8_t* wiped=normalized;
    for (utf8proc_ssize_t i=0;i<size;++i)
    {
        wiped[i]=0;
    }
    std::free(normalized);
    return Error{};

#else

    std::ignore=input;
    return commonError(CommonError::UNSUPPORTED);

#endif
}

//---------------------------------------------------------------

HATN_COMMON_NAMESPACE_END
