/*
    Copyright (c) 2024 - current, Evgeny Sidorov (decfile.com), All rights reserved.

    {{LICENSE}}
*/

/****************************************************************************/
/*

*/
/** @file clientserver/auth/clientauthprotocolsharedsecret.h
  */

/****************************************************************************/

#ifndef HATNAUTHPROTOCOLSHAREDSECRET_H
#define HATNAUTHPROTOCOLSHAREDSECRET_H

#include <hatn/crypt/keycontainer.h>
#include <hatn/crypt/ciphersuite.h>

#include <hatn/api/method.h>

#include <memory>

#include <hatn/clientserver/clientserver.h>
#include <hatn/clientserver/auth/clientauthprotocol.h>

HATN_CLIENT_SERVER_NAMESPACE_BEGIN

class SigninGenerationStore;

HATN_CLIENT_SERVER_EXPORT const api::Method& hssLogin();

class HATN_CLIENT_SERVER_EXPORT ClientAuthProtocolSharedSecretImpl : public ClientAuthProtocol
{
    public:

        ClientAuthProtocolSharedSecretImpl(const crypt::CipherSuites* cipherSuites=nullptr);

        void setCipherSuites(const crypt::CipherSuites* cipherSuites) noexcept
        {
            m_cipherSuites=cipherSuites;
        }

        const crypt::CipherSuites* cipherSuites() const noexcept
        {
            return m_cipherSuites;
        }

        void setSharedSecret(
            crypt::SecurePlainContainer sharedSecret
        )
        {
            m_sharedSecret=std::move(sharedSecret);
        }

        /**
         * @brief Set where the sign-in generation of the login is kept (see signingenerationstore.h).
         *
         * Sign-in v2 is offered only with a store: a client that signs in with v2 without keeping the generation is
         * refused later as a copy of itself.
         */
        void setSigninGenerationStore(std::shared_ptr<SigninGenerationStore> store) noexcept
        {
            m_generationStore=std::move(store);
        }

        //! Add to the negotiate request the protocol versions offered; none without a generation store (v1 only).
        void fillNegotiateProtocols(auth_negotiate_request::managed& request) const;

        //! Check if the protocol that the server chose can be run.
        bool acceptsProtocol(lib::string_view protocol, uint32_t version) const noexcept;

        Result<crypt::SecurePlainContainer> calculateSharedSecret(
            lib::string_view login,
            lib::string_view password,
            lib::string_view cipherSuiteId={}
        ) const;

        Error calculateMAC(
            lib::string_view challenge,
            common::ByteArray& targetBuf,
            lib::string_view cipherSuiteId={}
        ) const;

    protected:

        crypt::SecurePlainContainer m_sharedSecret;
        const crypt::CipherSuites* m_cipherSuites;
        std::shared_ptr<SigninGenerationStore> m_generationStore;
};

class ClientAuthProtocolSharedSecret : public ClientAuthProtocolSharedSecretImpl
{
    public:

        using ClientAuthProtocolSharedSecretImpl::ClientAuthProtocolSharedSecretImpl;

        template <typename ContextT, typename CallbackT, typename ClientT>
        void invoke(
            common::SharedPtr<ContextT> ctx,
            CallbackT callback,
            ClientT* client,
            common::SharedPtr<auth_negotiate_response::managed> authNegotiateResponse
        ) const;

    private:

        //! Sign-in v2: the callback runs once, after the new generation is stored.
        template <typename ContextT, typename CallbackT, typename ClientT>
        void invokeV2(
            common::SharedPtr<ContextT> ctx,
            CallbackT callback,
            ClientT* client,
            common::SharedPtr<auth_negotiate_response::managed> authNegotiateResponse
        ) const;

        template <typename StateT>
        void sendHss2Check(std::shared_ptr<StateT> state) const;
};

HATN_CLIENT_SERVER_NAMESPACE_END

#endif // HATNAUTHPROTOCOLSHAREDSECRET_H
