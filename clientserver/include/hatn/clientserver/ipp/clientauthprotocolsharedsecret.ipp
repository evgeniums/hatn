/*
    Copyright (c) 2024 - current, Evgeny Sidorov (decfile.com), All rights reserved.

    {{LICENSE}}
*/

/****************************************************************************/
/*

*/
/** @file clientserver/ipp/clientauthprotocolsharedsecret.ipp
  */

/****************************************************************************/

#ifndef HATNAUTHPROTOCOLSHAREDSECRET_IPP
#define HATNAUTHPROTOCOLSHAREDSECRET_IPP

#include <string>
#include <memory>
#include <type_traits>
#include <utility>

#include <hatn/common/threadwithqueue.h>

#include <hatn/logcontext/contextlogger.h>

#include <hatn/dataunit/visitors.h>
#include <hatn/dataunit/wirebufsolid.h>

#include <hatn/api/autherror.h>
#include <hatn/api/service.h>
#include <hatn/api/method.h>
#include <hatn/api/priority.h>
#include <hatn/api/client/clientresponse.h>

#include <hatn/clientserver/protomessagemap.h>

#include <hatn/clientserver/clientservererror.h>
#include <hatn/clientserver/protomessagemap.h>
#include <hatn/clientserver/auth/authprotocol.h>
#include <hatn/clientserver/auth/clientsession.h>
#include <hatn/clientserver/auth/clientauthprotocolsharedsecret.h>
#include <hatn/clientserver/auth/authprotocolhss2.h>
#include <hatn/clientserver/auth/hss2.h>
#include <hatn/clientserver/auth/signingenerationstore.h>

HATN_CLIENT_SERVER_NAMESPACE_BEGIN

namespace hss2detail {

//--------------------------------------------------------------------------

//! What a sign-in v2 keeps while it waits for the generation store and the server.
template <typename ContextT, typename CallbackT, typename ClientT>
struct SigninV2State
{
    SigninV2State(
            common::SharedPtr<ContextT> ctx,
            CallbackT callback,
            ClientT* client
        ) : ctx(std::move(ctx)),
            callback(std::move(callback)),
            client(client),
            clientCtx(client->sharedMainCtx()),
            thread(common::ThreadQWithTaskContext::current())
    {}

    //! End the turn, then answer the session. Called once.
    void done(const Error& ec, api::client::Response resp=api::client::Response{})
    {
        turn.reset();
        auto cb=std::move(callback);
        cb(std::move(ctx),ec,std::move(resp));
    }

    common::SharedPtr<ContextT> ctx;
    CallbackT callback;
    ClientT* client;
    //! Keeps the client alive while the sign-in waits for the generation store.
    decltype(std::declval<ClientT&>().sharedMainCtx()) clientCtx;
    //! The client thread, where the sign-in goes on after the store answered.
    common::ThreadQWithTaskContext* thread;

    common::SharedPtr<auth_negotiate_response::managed> negotiateResponse;
    std::string salt;
    std::string serverNonce;
    const crypt::CipherSuite* suite=nullptr;
    Hss2Keys keys;
    common::ByteArray authMessage;
    std::shared_ptr<SigninGenerationTurn> turn;
    api::client::Response response;
};

//! Run the handler on the client thread: the store answers on any thread.
template <typename StateT, typename HandlerT>
void onSigninThread(const std::shared_ptr<StateT>& state, HandlerT handler)
{
    if (state->thread==nullptr)
    {
        handler();
        return;
    }
    common::postAsyncTask(
        state->thread,
        state->ctx,
        [handler{std::move(handler)}](auto) mutable
        {
            handler();
        }
    );
}

//--------------------------------------------------------------------------

}

//--------------------------------------------------------------------------

template <typename ContextT, typename CallbackT, typename ClientT>
void ClientAuthProtocolSharedSecret::invoke(
        common::SharedPtr<ContextT> ctx,
        CallbackT callback,
        ClientT* client,
        common::SharedPtr<auth_negotiate_response::managed> authNegotiateResponse
    ) const
{
    HATN_CTX_SCOPE("authsharedsecret")

    // sign-in v2, if the server chose it
    const auto& protoField=authNegotiateResponse->field(auth_negotiate_response::protocol);
    if (protoField.field(api::auth_protocol::version).value()==AUTH_PROTOCOL_HATN_SHARED_SECRET_VERSION2)
    {
        invokeV2(std::move(ctx),std::move(callback),client,std::move(authNegotiateResponse));
        return;
    }

    // check message type
    bool msgTypeOk=authNegotiateResponse->fieldValue(auth_protocol_response::message_type) == auth_hss_challenge::conf().name;
    if (!msgTypeOk)
    {
        auto protoType=ProtoMessageMap::instance().findProtoByCpp(auth_hss_challenge::conf().name);
        auto msgProtoType=authNegotiateResponse->fieldValue(auth_protocol_response::message_type);
        msgTypeOk=msgProtoType == protoType;
    }
    if (!msgTypeOk)
    {
        auto ec=api::makeApiError(api::ApiAuthError::AUTH_NEGOTIATION_FAILED,api::ApiAuthErrorCategory::getCategory());
        HATN_CTX_ERROR_RECORDS(ec,"invalid message type in auth_negotiate_response",{"message_type",authNegotiateResponse->fieldValue(auth_protocol_response::message_type)})
        callback(std::move(ctx),ec,{});
        return;
    }

#if 0
    std::cout << "ClientAuthProtocolSharedSecret::invoke authNegotiateResponse: " << authNegotiateResponse->toString(true) << std::endl;
#endif

    // parse message
    Error ec;
    auth_hss_challenge::type challengeMsg{session()->factory()};
    du::WireBufSolidShared buf{authNegotiateResponse->field(auth_protocol_response::message).skippedNotParsedContent()};
    du::io::deserialize(challengeMsg,buf,ec);
    if (ec)
    {
        HATN_CTX_ERROR(ec,"failed to parse auth_hss_challenge in auth_negotiate_response")
        callback(std::move(ctx),api::makeApiError(api::ApiAuthError::AUTH_NEGOTIATION_FAILED,api::ApiAuthErrorCategory::getCategory()),{});
        return;
    }

    // prepare HSS auth request with MAC using shared secret
    auto req=session()->factory()->template createObject<auth_hss_check::managed>();
    ec=calculateMAC(challengeMsg.fieldValue(auth_hss_challenge::challenge),*req->field(auth_hss_check::mac).buf(true),challengeMsg.fieldValue(auth_hss_challenge::cipher_suite));
    if (ec)
    {
        HATN_CTX_ERROR(ec,"failed to calculate MAC")
        callback(std::move(ctx),clientServerError(ClientServerError::AUTH_PROCESSING_FAILED),{});
        return;
    }
    req->setFieldValue(auth_hss_check::token,authNegotiateResponse->fieldValue(auth_protocol_response::token));
    req->setFieldValue(auth_hss_check::login,session()->login());
    req->setFieldValue(auth_hss_check::topic,session()->topic());
#if 0
    std::cout << "ClientAuthProtocolSharedSecret::invoke req:" << req->toString(true) << std::endl;
#endif
    // define request callback
    auto reqCb=[callback=std::move(callback)](auto ctx, const Error& ec, api::client::Response response) mutable
    {
        HATN_CTX_SCOPE("authsharedsecretexeccb")

        if (ec)
        {
            HATN_CTX_DEBUG_RECORDS(1,"failed to send HSS to server",{"errm",ec.message()},{"errc",ec.codeString()})
            callback(std::move(ctx),ec,api::client::Response{});
            return;
        }

        // keep the error stated by the server (e.g. a revoked login), as negotiate does, instead of
        // losing it in the generic "auth completion failed" later. A 401 carries no error object and
        // stays on the existing path.
        if (!response.isSuccess() && response.error())
        {
            auto respError=response.error();
            HATN_CTX_DEBUG_RECORDS(1,"HSS rejected by server",{"errm",respError.message()},{"errc",respError.codeString()})
            callback(std::move(ctx),respError,api::client::Response{});
            return;
        }

        callback(std::move(ctx),Error{},std::move(response));
    };

    // prepare msg
    auto msg=typename ClientT::MessageType{auth_hss_check::conf().name};
    ec=msg.setContent(*req,session()->factory());
    if (ec)
    {
        HATN_CTX_ERROR(ec,"failed to prepare HSS check message")
        callback(std::move(ctx),clientServerError(ClientServerError::AUTH_PROCESSING_FAILED),api::client::Response{});
        return;
    }

    // send request to server
    ec=client->exec(
        ctx,
        std::move(reqCb),
        *session()->service(),
        hssLogin(),
        std::move(msg),
        session()->topic(),
        api::Priority::Highest,
        session()->timeoutSecs()
    );
    if (ec)
    {
        HATN_CTX_ERROR(ec,"failed to exec HSS check message")
        callback(std::move(ctx),clientServerError(ClientServerError::AUTH_PROCESSING_FAILED),api::client::Response{});
        return;
    }
}

//--------------------------------------------------------------------------

template <typename ContextT, typename CallbackT, typename ClientT>
void ClientAuthProtocolSharedSecret::invokeV2(
        common::SharedPtr<ContextT> ctx,
        CallbackT callback,
        ClientT* client,
        common::SharedPtr<auth_negotiate_response::managed> authNegotiateResponse
    ) const
{
    HATN_CTX_SCOPE("authsharedsecretv2")

    // check message type
    auto msgProtoType=authNegotiateResponse->fieldValue(auth_protocol_response::message_type);
    if (msgProtoType!=auth_hss2_challenge::conf().name
        &&
        msgProtoType!=ProtoMessageMap::instance().findProtoByCpp(auth_hss2_challenge::conf().name)
        )
    {
        auto ec=api::makeApiError(api::ApiAuthError::AUTH_NEGOTIATION_FAILED,api::ApiAuthErrorCategory::getCategory());
        HATN_CTX_ERROR_RECORDS(ec,"invalid message type in auth_negotiate_response",{"message_type",msgProtoType})
        callback(std::move(ctx),ec,api::client::Response{});
        return;
    }

    // parse message
    Error ec;
    auth_hss2_challenge::type challengeMsg{session()->factory()};
    du::WireBufSolidShared buf{authNegotiateResponse->field(auth_protocol_response::message).skippedNotParsedContent()};
    du::io::deserialize(challengeMsg,buf,ec);
    if (ec)
    {
        HATN_CTX_ERROR(ec,"failed to parse auth_hss2_challenge in auth_negotiate_response")
        callback(std::move(ctx),api::makeApiError(api::ApiAuthError::AUTH_NEGOTIATION_FAILED,api::ApiAuthErrorCategory::getCategory()),api::client::Response{});
        return;
    }

    auto state=std::make_shared<hss2detail::SigninV2State<ContextT,CallbackT,ClientT>>(std::move(ctx),std::move(callback),client);
    state->negotiateResponse=std::move(authNegotiateResponse);
    state->salt=std::string{challengeMsg.fieldValue(auth_hss2_challenge::salt)};
    state->serverNonce=std::string{challengeMsg.fieldValue(auth_hss2_challenge::server_nonce)};

    // K is what sign-in v1 sends, the keys of v2 are derived from it
    common::ByteArray k;
    auto cipherSuiteId=challengeMsg.fieldValue(auth_hss2_challenge::cipher_suite);
    ec=calculateMAC(state->salt,k,cipherSuiteId);
    if (!ec)
    {
        state->suite=m_cipherSuites->suite(cipherSuiteId);
        ec=hss2DeriveKeys(state->suite,lib::string_view{k.data(),k.size()},state->keys);
    }
    if (ec)
    {
        HATN_CTX_ERROR(ec,"failed to derive keys of sign-in v2")
        state->done(clientServerError(ClientServerError::AUTH_PROCESSING_FAILED));
        return;
    }

    // wait for the turn of the login and read its generation
    m_generationStore->begin(
        state->ctx.template staticCast<common::TaskContext>(),
        [this,state](common::SharedPtr<common::TaskContext>, const Error& ec, std::shared_ptr<SigninGenerationTurn> turn)
        {
            hss2detail::onSigninThread(
                state,
                [this,state,ec,turn{std::move(turn)}]() mutable
                {
                    HATN_CTX_SCOPE("authsharedsecretv2begincb")

                    state->turn=std::move(turn);
                    if (ec || !state->turn)
                    {
                        // never go on with an empty generation instead: the server would take it for a copy
                        HATN_CTX_ERROR(ec,"failed to read sign-in generation")
                        state->done(clientServerError(ClientServerError::AUTH_PROCESSING_FAILED));
                        return;
                    }
                    sendHss2Check(std::move(state));
                }
            );
        }
    );
}

//--------------------------------------------------------------------------

template <typename StateT>
void ClientAuthProtocolSharedSecret::sendHss2Check(std::shared_ptr<StateT> state) const
{
    HATN_CTX_SCOPE("authsharedsecretv2check")

    const auto& generation=state->turn->generation();
    common::ByteArray clientNonce;
    common::ByteArray proof;
    auto ec=hss2ClientNonce(state->suite,clientNonce);
    if (!ec)
    {
        hss2AuthMessage(
            state->authMessage,
            session()->login(),
            session()->topic(),
            state->salt,
            state->serverNonce,
            lib::string_view{clientNonce.data(),clientNonce.size()},
            lib::string_view{generation.data(),generation.size()}
        );
        ec=hss2Proof(state->suite,state->keys,state->authMessage,proof);
    }
    if (ec)
    {
        HATN_CTX_ERROR(ec,"failed to calculate proof of sign-in v2")
        state->done(clientServerError(ClientServerError::AUTH_PROCESSING_FAILED));
        return;
    }

    auto req=session()->factory()->template createObject<auth_hss2_check::managed>();
    req->setFieldValue(auth_hss2_check::token,state->negotiateResponse->fieldValue(auth_protocol_response::token));
    req->setFieldValue(auth_hss2_check::login,session()->login());
    req->setFieldValue(auth_hss2_check::topic,session()->topic());
    req->field(auth_hss2_check::client_nonce).buf(true)->load(clientNonce.data(),clientNonce.size());
    if (!generation.isEmpty())
    {
        req->field(auth_hss2_check::generation).buf(true)->load(generation.data(),generation.size());
    }
    req->field(auth_hss2_check::proof).buf(true)->load(proof.data(),proof.size());

    // one attempt: a refusal is reported as it is
    auto reqCb=[this,state](auto, const Error& ec, api::client::Response response) mutable
    {
        HATN_CTX_SCOPE("authsharedsecretv2execcb")

        if (ec)
        {
            HATN_CTX_DEBUG_RECORDS(1,"failed to send HSS to server",{"errm",ec.message()},{"errc",ec.codeString()})
            state->done(ec);
            return;
        }

        if (!response.isSuccess())
        {
            // the error stated by the server (e.g. device_cloned) goes up as it is, so that the session latches it
            auto respError=response.error();
            if (respError)
            {
                HATN_CTX_DEBUG_RECORDS(1,"HSS rejected by server",{"errm",respError.message()},{"errc",respError.codeString()})
                state->done(respError);
                return;
            }
            state->done(clientServerError(ClientServerError::AUTH_COMPLETION_FAILED));
            return;
        }

        // check that it is the server that has the keys of the login
        Error parseEc;
        auth_hss2_complete::managed completeMsg{session()->factory()};
        if (response.messageType()==auth_complete::conf().name)
        {
            du::WireBufSolidShared buf{response.messageData()};
            du::io::deserialize(completeMsg,buf,parseEc);
        }
        else
        {
            parseEc=clientServerError(ClientServerError::AUTH_COMPLETION_FAILED);
        }
        if (parseEc)
        {
            HATN_CTX_ERROR_RECORDS(parseEc,"invalid auth complete message",{"message_type",response.messageType()})
            state->done(clientServerError(ClientServerError::AUTH_COMPLETION_FAILED));
            return;
        }
        auto newGeneration=completeMsg.fieldValue(auth_hss2_complete::generation);
        auto signatureEc=hss2CheckServerSignature(
            state->suite,
            state->keys,
            state->authMessage,
            newGeneration,
            completeMsg.fieldValue(auth_hss2_complete::server_signature)
        );
        if (signatureEc)
        {
            HATN_CTX_ERROR(signatureEc,"invalid server signature, the answer is dropped")
            state->done(clientServerError(ClientServerError::AUTH_COMPLETION_FAILED));
            return;
        }

        if (newGeneration.empty())
        {
            state->done(Error{},std::move(response));
            return;
        }

        // the new generation must be stored before the token is used
        common::ByteArray generation;
        generation.load(newGeneration.data(),newGeneration.size());
        state->response=std::move(response);
        auto turn=state->turn;
        turn->save(
            state->ctx.template staticCast<common::TaskContext>(),
            std::move(generation),
            [state](common::SharedPtr<common::TaskContext>, const Error& ec)
            {
                hss2detail::onSigninThread(
                    state,
                    [state,ec]()
                    {
                        HATN_CTX_SCOPE("authsharedsecretv2savecb")

                        if (ec)
                        {
                            HATN_CTX_ERROR(ec,"failed to store sign-in generation, the token is dropped")
                            state->done(clientServerError(ClientServerError::AUTH_PROCESSING_FAILED));
                            return;
                        }
                        state->done(Error{},std::move(state->response));
                    }
                );
            }
        );
    };

    // prepare msg
    auto msg=typename std::remove_pointer_t<decltype(state->client)>::MessageType{auth_hss_check::conf().name};
    ec=msg.setContent(*req,session()->factory());
    if (ec)
    {
        HATN_CTX_ERROR(ec,"failed to prepare HSS check message")
        state->done(clientServerError(ClientServerError::AUTH_PROCESSING_FAILED));
        return;
    }

    // send request to server
    ec=state->client->exec(
        state->ctx,
        std::move(reqCb),
        *session()->service(),
        hssLogin(),
        std::move(msg),
        session()->topic(),
        api::Priority::Highest,
        session()->timeoutSecs()
    );
    if (ec)
    {
        HATN_CTX_ERROR(ec,"failed to exec HSS check message")
        state->done(clientServerError(ClientServerError::AUTH_PROCESSING_FAILED));
        return;
    }
}

//--------------------------------------------------------------------------

HATN_CLIENT_SERVER_NAMESPACE_END

#endif // HATNAUTHPROTOCOLSHAREDSECRET_IPP
