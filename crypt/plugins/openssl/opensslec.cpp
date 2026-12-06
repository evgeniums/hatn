/*
    Copyright (c) 2020 - current, Evgeny Sidorov (decfile.com), All rights reserved.
    
    Distributed under the Boost Software License, Version 1.0. (See accompanying
    file LICENSE or copy at http://www.boost.org/LICENSE_1_0.txt)

*/

/****************************************************************************/
/** @file crypt/plugins/openssl/opensslec.cpp
 *
 * 	Elliptic curves cryptography with OpenSSL backend
 *
 */
/****************************************************************************/

#include <cstring>
#include <memory>

#include <openssl/obj_mac.h>
#include <openssl/objects.h>
#include <openssl/asn1.h>
#include <openssl/bn.h>

#include <hatn/common/makeshared.h>

#include <hatn/crypt/encrypthmac.h>

#include <hatn/crypt/plugins/openssl/opensslerror.h>
#include <hatn/crypt/plugins/openssl/opensslutils.h>

#include <hatn/crypt/plugins/openssl/opensslprivatekey.h>
#include <hatn/crypt/plugins/openssl/opensslprivatekey.ipp>
#include <hatn/crypt/plugins/openssl/opensslec.h>

HATN_OPENSSL_NAMESPACE_BEGIN

namespace {

//! NID of a curve given by its SECG name when OpenSSL knows the curve under another name, 0 otherwise.
int secgCurveNid(const char* name) noexcept
{
    if (name==nullptr)
    {
        return 0;
    }
    if (::strcmp(name,"secp256r1")==0)
    {
        return NID_X9_62_prime256v1;
    }
    if (::strcmp(name,"secp192r1")==0)
    {
        return NID_X9_62_prime192v1;
    }
    return 0;
}

//! Number of bytes of a DER length field.
size_t derLengthSize(size_t length) noexcept
{
    if (length<128)
    {
        return 1;
    }
    size_t n=1;
    while (length>0)
    {
        ++n;
        length>>=8;
    }
    return n;
}

//! Write a DER length field, returns the number of written bytes.
size_t derPutLength(unsigned char* out, size_t length) noexcept
{
    if (length<128)
    {
        out[0]=static_cast<unsigned char>(length);
        return 1;
    }
    size_t bytes=derLengthSize(length)-1;
    out[0]=static_cast<unsigned char>(0x80|bytes);
    for (size_t i=0;i<bytes;i++)
    {
        out[bytes-i]=static_cast<unsigned char>(length&0xFF);
        length>>=8;
    }
    return bytes+1;
}

}

/******************* ECPrivateKey ********************/

//---------------------------------------------------------------
Error ECPrivateKey::doImportFromBuf(const char *buf, size_t size, ContainerFormat format, bool keepContent)
{
    if (format!=ContainerFormat::RAW_PLAIN)
    {
        if (format==ContainerFormat::RAW_ENCRYPTED)
        {
            return cryptError(CryptError::UNSUPPORTED_KEY_FORMAT);
        }
        return OpenSslPrivateKey::doImportFromBuf(buf,size,format,keepContent);
    }

    if (m_curveNid.val==0)
    {
        return cryptError(CryptError::INVALID_ALGORITHM);
    }

    ::ERR_clear_error();

    std::unique_ptr<EC_GROUP,void(*)(EC_GROUP*)> group(::EC_GROUP_new_by_curve_name(m_curveNid.val),&::EC_GROUP_free);
    if (!group)
    {
        return makeLastSslError(CryptError::KEY_INITIALIZATION_FAILED);
    }
    const BIGNUM* order=::EC_GROUP_get0_order(group.get());
    if (order==nullptr)
    {
        return makeLastSslError(CryptError::KEY_INITIALIZATION_FAILED);
    }

    // the scalar must have exactly the byte length of the curve order
    const size_t scalarSize=static_cast<size_t>((::BN_num_bits(order)+7)/8);
    if (size!=scalarSize)
    {
        return cryptError(CryptError::INVALID_KEY_LENGTH);
    }

    // the scalar must be in the range 1..order-1
    std::unique_ptr<BIGNUM,void(*)(BIGNUM*)> scalar(
        ::BN_bin2bn(reinterpret_cast<const unsigned char*>(buf),static_cast<int>(size),nullptr),
        &::BN_clear_free
    );
    if (!scalar)
    {
        return makeLastSslError(CryptError::KEY_INITIALIZATION_FAILED);
    }
    if (::BN_is_zero(scalar.get()) || ::BN_cmp(scalar.get(),order)>=0)
    {
        return cryptError(CryptError::KEY_INITIALIZATION_FAILED);
    }

    // DER of the curve OID
    const ASN1_OBJECT* oid=::OBJ_nid2obj(m_curveNid.val);
    if (oid==nullptr)
    {
        return makeLastSslError(CryptError::KEY_INITIALIZATION_FAILED);
    }
    unsigned char oidDer[32];
    const int oidSize=::i2d_ASN1_OBJECT(oid,nullptr);
    if (oidSize<=0 || static_cast<size_t>(oidSize)>sizeof(oidDer))
    {
        return makeLastSslError(CryptError::KEY_INITIALIZATION_FAILED);
    }
    {
        unsigned char* p=oidDer;
        if (::i2d_ASN1_OBJECT(oid,&p)!=oidSize)
        {
            return makeLastSslError(CryptError::KEY_INITIALIZATION_FAILED);
        }
    }

    // SEC1 ECPrivateKey without the public key, which OpenSSL and BoringSSL compute on parsing:
    //   SEQUENCE { INTEGER 1, OCTET STRING scalar, [0] OID }
    const size_t privTlv=1+derLengthSize(size)+size;
    const size_t paramsTlv=1+derLengthSize(static_cast<size_t>(oidSize))+static_cast<size_t>(oidSize);
    const size_t bodySize=3+privTlv+paramsTlv;
    const size_t totalSize=1+derLengthSize(bodySize)+bodySize;

    common::MemoryLockedArray der;
    der.resize(totalSize);
    {
        auto* p=reinterpret_cast<unsigned char*>(der.data());
        *p++=0x30;
        p+=derPutLength(p,bodySize);
        *p++=0x02;
        *p++=0x01;
        *p++=0x01;
        *p++=0x04;
        p+=derPutLength(p,size);
        ::memcpy(p,buf,size);
        p+=size;
        *p++=0xA0;
        p+=derPutLength(p,static_cast<size_t>(oidSize));
        ::memcpy(p,oidDer,static_cast<size_t>(oidSize));
        p+=oidSize;
        Assert(static_cast<size_t>(p-reinterpret_cast<unsigned char*>(der.data()))==totalSize,"Invalid size of DER of EC private key");
    }

    const unsigned char* derData=reinterpret_cast<const unsigned char*>(der.data());
    EVP_PKEY* pkey=::d2i_PrivateKey(EVP_PKEY_EC,nullptr,&derData,static_cast<long>(der.size()));
    if (pkey==nullptr)
    {
        return makeLastSslError(CryptError::KEY_INITIALIZATION_FAILED);
    }

    nativeHandler().reset();
    nativeHandler().handler=pkey;

    if (keepContent)
    {
        loadContent(buf,size);
        setFormat(format);
    }
    return Error();
}

//---------------------------------------------------------------
Error ECPrivateKey::doGenerate()
{
    // generate parameters
    common::NativeHandler<EVP_PKEY_CTX,detail::PkeyCtxTraits> pctx(::EVP_PKEY_CTX_new_id(EVP_PKEY_EC,alg()->engine()->nativeHandler<ENGINE>()));
    if (pctx.isNull())
    {
        return makeLastSslError(CryptError::KEY_INITIALIZATION_FAILED);
    }
    if (::EVP_PKEY_paramgen_init(pctx.handler)!=1)
    {
        return makeLastSslError(CryptError::KEY_INITIALIZATION_FAILED);
    }
    if (::EVP_PKEY_CTX_set_ec_paramgen_curve_nid(pctx.handler,m_curveNid.val)!=1)
    {
        return makeLastSslError(CryptError::KEY_INITIALIZATION_FAILED);
    }
    common::NativeHandler<EVP_PKEY,detail::PkeyTraits> params;
    if (::EVP_PKEY_paramgen(pctx.handler,&params.handler)!=1)
    {
        return makeLastSslError(CryptError::KEY_INITIALIZATION_FAILED);
    }

    // generate key
    common::NativeHandler<EVP_PKEY_CTX,detail::PkeyCtxTraits> ctx(::EVP_PKEY_CTX_new(params.handler,alg()->engine()->nativeHandler<ENGINE>()));
    if (ctx.isNull())
    {
        return makeLastSslError(CryptError::KEY_INITIALIZATION_FAILED);
    }
    if (::EVP_PKEY_keygen_init(ctx.handler)!=1)
    {
        return makeLastSslError(CryptError::KEY_INITIALIZATION_FAILED);
    }
    if (::EVP_PKEY_keygen(ctx.handler,&nativeHandler().handler)!=1)
    {
        return makeLastSslError(CryptError::KEY_INITIALIZATION_FAILED);
    }

    return Error();
}

/******************* ECAlg ********************/

//! Elliptic Curves method stub
class ECMethod
{
    public:
        static const ECMethod* stub()
        {
            static ECMethod m;
            return &m;
        }
};

//---------------------------------------------------------------
ECAlg::ECAlg(const CryptEngine* engine, CryptAlgorithm::Type type, const char* name,
             const std::vector<std::string>& parts) noexcept
    : OpenSslSignatureAlg(engine,type,name),
      m_curveNid(0)
{
    if (parts.size()==1)
    {
        const auto& curveName=parts[0];
        init(curveName.c_str());
    }
    else
    {
        const auto& curveName=parts[1];
        init(curveName.c_str());
    }
}

//---------------------------------------------------------------
ECAlg::ECAlg(const CryptEngine* engine, CryptAlgorithm::Type type, const char* curveName)
    : OpenSslSignatureAlg(engine,type,curveName),
      m_curveNid(0)
{
    init(curveName);
}

//---------------------------------------------------------------
common::SharedPtr<PrivateKey> ECAlg::createPrivateKey() const
{
    auto key=common::makeShared<ECPrivateKey>();
    key->setCurveNid(m_curveNid);
    key->setAlg(this);
    return key;
}

//---------------------------------------------------------------
std::vector<std::string> ECAlg::listCurves()
{
    std::vector<std::string> curves;
    size_t count=::EC_get_builtin_curves(NULL,0);
    if (count>0)
    {
        curves.reserve(count);
        std::vector<EC_builtin_curve> nativeCurves(count);
        size_t count1=EC_get_builtin_curves(nativeCurves.data(),count);
        Assert(count==count1,"Invalid number of built-in elliptic currves");
        for (size_t i=0;i<count;i++)
        {
            curves.emplace_back(::OBJ_nid2sn(nativeCurves[i].nid));
        }
    }
    return curves;
}

//---------------------------------------------------------------
void ECAlg::init(const char *curveName) noexcept
{
    m_curveNid=::OBJ_txt2nid(curveName);
    if (m_curveNid<=0)
    {
        m_curveNid=::EC_curve_nist2nid(curveName);
        if (m_curveNid<=0)
        {
            // SECG names of the curves that OpenSSL knows under their X9.62 names. OpenSSL itself
            // does not resolve these in the library (the openssl command line tool maps them before
            // calling it), while they are the names used by most specifications and cipher suites.
            m_curveNid=secgCurveNid(curveName);
            if (m_curveNid<=0)
            {
                return;
            }
        }
    }
    setHandler(ECMethod::stub());
}

//---------------------------------------------------------------

HATN_OPENSSL_NAMESPACE_END
