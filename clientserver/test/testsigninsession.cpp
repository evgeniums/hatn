/*
    Copyright (c) 2024 - current, Evgeny Sidorov (decfile.com), All rights reserved.

    {{LICENSE}}
*/

/****************************************************************************/
/*

*/
/** @file clientserver/test/testsigninsession.cpp
  *
  * Sign-in of a session with a shared secret against a fake server: negotiate, sign-in v1 and v2,
  * and what the client does with the sign-in generation store. Nothing is sent over a network.
  */

/****************************************************************************/

#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <boost/test/unit_test.hpp>

#include <hatn_test_config.h>

#include <hatn/common/apierror.h>
#include <hatn/common/nativeerror.h>

#include <hatn/logcontext/context.h>

#include <hatn/crypt/cryptplugin.h>
#include <hatn/crypt/ciphersuite.h>

#include <hatn/dataunit/visitors.h>
#include <hatn/dataunit/wirebufsolid.h>

#include <hatn/api/apiliberror.h>
#include <hatn/api/autherror.h>
#include <hatn/api/service.h>
#include <hatn/api/method.h>
#include <hatn/api/message.h>
#include <hatn/api/priority.h>
#include <hatn/api/client/clientresponse.h>

#include <hatn/clientserver/clientservererror.h>
#include <hatn/clientserver/auth/authprotocol.h>
#include <hatn/clientserver/auth/authprotocolhss2.h>
#include <hatn/clientserver/auth/clientsessionsharedsecret.h>
#include <hatn/clientserver/auth/hss2.h>
#include <hatn/clientserver/auth/signingenerationstore.h>

#include <hatn/test/multithreadfixture.h>

#include <initcryptplugin.h>

#include <hatn/dataunit/ipp/syntax.ipp>
#include <hatn/dataunit/ipp/wirebuf.ipp>
#include <hatn/dataunit/ipp/objectid.ipp>

#include <hatn/api/ipp/auth.ipp>
#include <hatn/api/ipp/message.ipp>
#include <hatn/api/ipp/session.ipp>
#include <hatn/api/ipp/makeapierror.ipp>
#include <hatn/clientserver/ipp/clientsession.ipp>
#include <hatn/clientserver/ipp/clientauthprotocolsharedsecret.ipp>

namespace hatn {

namespace test {

HATN_COMMON_USING
HATN_CRYPT_USING
HATN_CLIENT_SERVER_USING

namespace {

namespace hapi=HATN_API_NAMESPACE;
namespace hclient=HATN_API_NAMESPACE::client;
namespace du=HATN_DATAUNIT_NAMESPACE;

constexpr const char* SigninSuiteJson=R"({
  "id":"hss2suite",
  "aead":"chacha20-poly1305",
  "pbkdf":"pbkdf2/sha256",
  "digest":"sha256",
  "mac":"HMAC/sha256",
  "hkdf":"sha256"
})";

constexpr const char* SigninSuiteId="hss2suite";
constexpr const char* SigninSecret="correct horse battery staple";
constexpr const char* SigninLogin="login1";
constexpr const char* SigninTopic="topic1";
constexpr const char* SigninSalt="Xb2kPq9rTzAm4Cde";
constexpr const char* SigninServerNonce="server-nonce-0123456789abcdef012";
constexpr const char* OldGeneration="old-generation01";
constexpr const char* NextGeneration="new-generation02";

constexpr const char* NegotiatePath="evgo.Auth/Negotiate";
constexpr const char* LoginPath="evgo.Auth/Login";

template <typename ViewT>
std::string str(const ViewT& value)
{
    return std::string{value.data(),value.size()};
}

std::shared_ptr<CipherSuites> prepareSigninSuites(std::shared_ptr<CryptPlugin>& plugin)
{
    auto engine=std::make_shared<CryptEngine>(plugin.get());
    auto suites=std::make_shared<CipherSuites>();
    suites->setDefaultEngine(engine);

    auto suite=std::make_shared<CipherSuite>();
    auto ec=suite->loadFromJSON(std::string{SigninSuiteJson});
    BOOST_REQUIRE(!ec);
    suites->addSuite(suite);
    suites->setDefaultSuite(suite);
    return suites;
}

SecurePlainContainer signinSecret()
{
    SecurePlainContainer secret;
    secret.loadContent(lib::string_view{SigninSecret});
    return secret;
}

//********************** Generation store **********************

class FakeStore : public SigninGenerationStore
{
    public:

        class Turn : public SigninGenerationTurn
        {
            public:

                explicit Turn(FakeStore* store) : m_store(store)
                {
                    m_generation.load(store->stored.data(),store->stored.size());
                    ++m_store->openTurns;
                }

                ~Turn() override
                {
                    --m_store->openTurns;
                }

                const ByteArray& generation() const noexcept override
                {
                    return m_generation;
                }

                void save(SharedPtr<TaskContext> ctx, ByteArray newGeneration, SaveCb cb) override
                {
                    ++m_store->saves;
                    auto* store=m_store;
                    std::string value{newGeneration.data(),newGeneration.size()};
                    auto complete=[store,value,ctx,cb]()
                    {
                        if (store->failSave)
                        {
                            cb(ctx,commonError(CommonError::ABORTED));
                            return;
                        }
                        store->stored=value;
                        cb(ctx,Error{});
                    };
                    if (store->holdSave)
                    {
                        store->heldSave=std::move(complete);
                        return;
                    }
                    complete();
                }

            private:

                FakeStore* m_store;
                ByteArray m_generation;
        };

        void begin(SharedPtr<TaskContext> ctx, BeginCb cb) override
        {
            ++begins;
            if (failBegin)
            {
                cb(std::move(ctx),commonError(CommonError::ABORTED),std::shared_ptr<SigninGenerationTurn>{});
                return;
            }
            cb(std::move(ctx),Error{},std::make_shared<Turn>(this));
        }

        //! Finish a save that was held.
        void completeSave()
        {
            auto save=std::move(heldSave);
            heldSave=std::function<void()>{};
            BOOST_REQUIRE(static_cast<bool>(save));
            save();
        }

        std::string stored=OldGeneration;
        bool failBegin=false;
        bool failSave=false;
        bool holdSave=false;

        int begins=0;
        int saves=0;
        int openTurns=0;

        std::function<void()> heldSave;
};

//********************** Client with a fake server **********************

class FakeClient
{
    public:

        // as the gRPC client sends it: the content alone, not a field of a native request
        using MessageType=hapi::Message<hana::false_,du::WireData>;

        // what the server does
        uint32_t version=AUTH_PROTOCOL_HATN_SHARED_SECRET_VERSION2;
        std::string newGeneration=NextGeneration;
        bool breakSignature=false;
        std::string refuseStatus;

        // what the server received
        std::vector<std::string> paths;
        std::vector<uint32_t> offered;
        std::string checkGeneration;
        bool credentialOk=false;

        explicit FakeClient(std::shared_ptr<CipherSuites> suites)
            : m_suites(std::move(suites)),
              m_ctx(HATN_LOGCONTEXT_NAMESPACE::makeLogCtx())
        {
            ClientAuthProtocolSharedSecretImpl auth{m_suites.get()};
            auth.setSharedSecret(signinSecret());
            auto ec=auth.calculateMAC(SigninSalt,m_k,SigninSuiteId);
            BOOST_REQUIRE(!ec);
            ec=hss2DeriveKeys(suite(),lib::string_view{m_k.data(),m_k.size()},m_keys);
            BOOST_REQUIRE(!ec);
        }

        auto sharedMainCtx() const
        {
            return m_ctx;
        }

        template <typename ContextT, typename CallbackT>
        Error exec(
            SharedPtr<ContextT> ctx,
            CallbackT callback,
            const hapi::Service& service,
            const hapi::Method& method,
            MessageType message,
            lib::string_view /*topic*/,
            hapi::Priority /*priority*/,
            uint32_t /*timeoutSecs*/
        )
        {
            std::string path=str(service.package())+"."+str(service.name())+"/"+str(method.name());
            paths.push_back(path);

            std::string content;
            for (const auto& buf : message.chainBuffers())
            {
                content.append(buf.data(),buf.size());
            }
            auto response=str(method.name())==AuthNegotiateMethodName ? negotiate(content) : check(content);

            // the answer comes later, as from a network
            m_replies.emplace_back(
                [callback{std::move(callback)},ctx{std::move(ctx)},response{std::move(response)}]() mutable
                {
                    callback(std::move(ctx),Error{},std::move(response));
                }
            );
            return OK;
        }

        //! Deliver the answers, including those of the requests sent while delivering.
        void run()
        {
            while (!m_replies.empty())
            {
                auto reply=std::move(m_replies.front());
                m_replies.pop_front();
                reply();
            }
        }

    private:

        const CipherSuite* suite() const
        {
            return m_suites->suite(lib::string_view{});
        }

        template <typename UnitT>
        static bool parse(UnitT& unit, const std::string& content)
        {
            du::WireBufSolid buf{content.data(),content.size(),true};
            return du::io::deserialize(unit,buf);
        }

        template <typename UnitT>
        static hclient::Response answer(const UnitT& unit, const char* messageType)
        {
            du::WireBufSolidShared buf{HATN_COMMON_NAMESPACE::pmr::AllocatorFactory::getDefault()};
            Error ec;
            du::io::serialize(unit,buf,ec);
            BOOST_REQUIRE(!ec);

            hclient::Response response;
            response.setMessageType(messageType);
            response.setMessageData(buf.sharedMainContainer());
            return response;
        }

        template <typename UnitT, typename FieldT>
        static void fillToken(UnitT& unit, const FieldT& field)
        {
            auto* token=unit.field(field).mutableValue();
            token->field(auth_with_token::token).buf(true)->load("token",5);
            token->setFieldValue(auth_with_token::tag,"tag");
        }

        hclient::Response negotiate(const std::string& content)
        {
            auth_negotiate_request::managed request;
            BOOST_REQUIRE(parse(request,content));
            offered.clear();
            const auto& protocols=request.field(auth_negotiate_request::protocols);
            for (size_t i=0;i<protocols.count();i++)
            {
                offered.push_back(protocols.at(i).fieldValue(HATN_API_NAMESPACE::auth_protocol::version));
            }

            auth_negotiate_response::managed response;
            auto* protocol=response.field(auth_negotiate_response::protocol).mutableValue();
            protocol->setFieldValue(HATN_API_NAMESPACE::auth_protocol::protocol,AUTH_PROTOCOL_HATN_SHARED_SECRET);
            protocol->setFieldValue(HATN_API_NAMESPACE::auth_protocol::version,version);
            response.field(auth_protocol_response::token).buf(true)->load("negotiate",9);

            const std::string salt{SigninSalt};
            if (version==AUTH_PROTOCOL_HATN_SHARED_SECRET_VERSION2)
            {
                auto challenge=makeShared<auth_hss2_challenge::managed>();
                const std::string serverNonce{SigninServerNonce};
                challenge->field(auth_hss2_challenge::salt).buf(true)->load(salt.data(),salt.size());
                challenge->field(auth_hss2_challenge::server_nonce).buf(true)->load(serverNonce.data(),serverNonce.size());
                challenge->setFieldValue(auth_hss2_challenge::cipher_suite,SigninSuiteId);
                response.field(auth_protocol_response::message).set(std::move(challenge));
                response.field(auth_protocol_response::message_type).set(auth_hss2_challenge::conf().name);
            }
            else
            {
                auto challenge=makeShared<auth_hss_challenge::managed>();
                challenge->field(auth_hss_challenge::challenge).buf(true)->load(salt.data(),salt.size());
                challenge->setFieldValue(auth_hss_challenge::cipher_suite,SigninSuiteId);
                response.field(auth_protocol_response::message).set(std::move(challenge));
                response.field(auth_protocol_response::message_type).set(auth_hss_challenge::conf().name);
            }

            return answer(response,auth_negotiate_response::conf().name);
        }

        hclient::Response refusal() const
        {
            auto native=std::make_shared<NativeError>(-1,&hapi::ApiLibErrorCategory::getCategory());
            ApiError apiError{-1};
            native->setApiError(std::move(apiError));
            native->mutableApiError()->setStatus(refuseStatus);
            native->mutableApiError()->setDisposition(ApiErrorDisposition::Permanent);

            hclient::Response response;
            response.setStatus(hapi::ApiResponseStatus::Forbidden);
            response.setError(hapi::apiLibError(hapi::ApiLibError::SERVER_RESPONDED_WITH_ERROR,std::move(native)));
            return response;
        }

        hclient::Response check(const std::string& content)
        {
            if (!refuseStatus.empty())
            {
                return refusal();
            }

            if (version!=AUTH_PROTOCOL_HATN_SHARED_SECRET_VERSION2)
            {
                auth_hss_check::managed request;
                BOOST_REQUIRE(parse(request,content));
                credentialOk=str(request.fieldValue(auth_hss_check::mac))==std::string{m_k.data(),m_k.size()};

                auth_complete::managed complete;
                fillToken(complete,auth_complete::session_token);
                fillToken(complete,auth_complete::refresh_token);
                return answer(complete,auth_complete::conf().name);
            }

            auth_hss2_check::managed request;
            BOOST_REQUIRE(parse(request,content));
            checkGeneration=str(request.fieldValue(auth_hss2_check::generation));

            ByteArray authMessage;
            hss2AuthMessage(
                authMessage,
                SigninLogin,
                SigninTopic,
                SigninSalt,
                SigninServerNonce,
                request.fieldValue(auth_hss2_check::client_nonce),
                checkGeneration
            );
            ByteArray proof;
            auto ec=hss2Proof(suite(),m_keys,authMessage,proof);
            BOOST_REQUIRE(!ec);
            credentialOk=str(request.fieldValue(auth_hss2_check::proof))==std::string{proof.data(),proof.size()};

            // server_signature is HMAC(ServerKey,AuthMessage||lp(new_generation)). With a zero client key
            // and the server key in the place of the stored key, the proof function computes just that HMAC.
            Hss2Keys signing;
            signing.storedKey.load(m_keys.serverKey.data(),m_keys.serverKey.size());
            signing.clientKey.resize(m_keys.serverKey.size());
            for (size_t i=0;i<signing.clientKey.size();i++)
            {
                signing.clientKey.data()[i]=0;
            }
            ByteArray signedMessage;
            signedMessage.append(authMessage.data(),authMessage.size());
            const char length[4]={0,0,0,static_cast<char>(newGeneration.size())};
            signedMessage.append(length,sizeof(length));
            signedMessage.append(newGeneration.data(),newGeneration.size());
            ByteArray signature;
            ec=hss2Proof(suite(),signing,signedMessage,signature);
            BOOST_REQUIRE(!ec);
            if (breakSignature)
            {
                signature.data()[0]^=1;
            }

            auth_hss2_complete::managed complete;
            fillToken(complete,auth_hss2_complete::session_token);
            fillToken(complete,auth_hss2_complete::refresh_token);
            complete.field(auth_hss2_complete::server_signature).buf(true)->load(signature.data(),signature.size());
            if (!newGeneration.empty())
            {
                complete.field(auth_hss2_complete::generation).buf(true)->load(newGeneration.data(),newGeneration.size());
            }
            return answer(complete,auth_complete::conf().name);
        }

        std::shared_ptr<CipherSuites> m_suites;
        decltype(HATN_LOGCONTEXT_NAMESPACE::makeLogCtx()) m_ctx;
        ByteArray m_k;
        Hss2Keys m_keys;
        std::deque<std::function<void()>> m_replies;
};

//********************** Session **********************

struct SignIn
{
    SignIn(std::shared_ptr<CryptPlugin>& plugin, bool withStore=true)
        : suites(prepareSigninSuites(plugin)),
          store(std::make_shared<FakeStore>()),
          client(suites),
          wrapper(makeSessionSharedSecretContext())
    {
        // the store is answered inline only when the test thread has no task queue
        BOOST_REQUIRE(ThreadQWithTaskContext::current()==nullptr);

        auto& impl=wrapper.session().sessionImpl();
        impl.setLogin(SigninLogin,SigninTopic);
        impl.setTokensUpdatedCb(
            [this](ByteArrayShared,ByteArrayShared)
            {
                ++tokens;
            }
        );
        auto& auth=impl.template get<ClientAuthProtocolSharedSecret>();
        auth.setCipherSuites(suites.get());
        auth.setSharedSecret(signinSecret());
        if (withStore)
        {
            auth.setSigninGenerationStore(store);
        }
    }

    //! One refresh of the session, with the answers of the server delivered.
    void refresh()
    {
        wrapper.session().refresh(
            HATN_LOGCONTEXT_NAMESPACE::makeLogCtx(),
            [this](TaskContextShared, const Error& ec)
            {
                ++answers;
                error=ec;
            },
            &client
        );
        client.run();
    }

    bool failedWith(ClientServerError code) const
    {
        return error.is(code,ClientServerErrorCategory::getCategory());
    }

    std::shared_ptr<CipherSuites> suites;
    std::shared_ptr<FakeStore> store;
    FakeClient client;
    decltype(makeSessionSharedSecretContext()) wrapper;

    int tokens=0;
    int answers=0;
    Error error;
};

template <typename HandlerT>
void eachSigninPlugin(HandlerT handler)
{
    CryptPluginTest::instance().eachPlugin<CryptTestTraits>(handler);
}

}

BOOST_FIXTURE_TEST_SUITE(TestSigninSession,CryptTestFixture)

BOOST_AUTO_TEST_CASE(SignInV2)
{
    eachSigninPlugin(
        [](std::shared_ptr<CryptPlugin>& plugin)
        {
            SignIn signin{plugin};
            signin.store->holdSave=true;
            signin.refresh();

            BOOST_REQUIRE_EQUAL(signin.client.paths.size(),static_cast<size_t>(2));
            BOOST_CHECK_EQUAL(signin.client.paths[0],std::string{NegotiatePath});
            BOOST_CHECK_EQUAL(signin.client.paths[1],std::string{LoginPath});
            BOOST_REQUIRE_EQUAL(signin.client.offered.size(),static_cast<size_t>(2));
            BOOST_CHECK_EQUAL(signin.client.offered[0],AUTH_PROTOCOL_HATN_SHARED_SECRET_VERSION2);
            BOOST_CHECK_EQUAL(signin.client.offered[1],AUTH_PROTOCOL_HATN_SHARED_SECRET_VERSION);
            BOOST_CHECK_EQUAL(signin.client.checkGeneration,std::string{OldGeneration});
            BOOST_CHECK(signin.client.credentialOk);

            // the token is not used before the new generation is stored
            BOOST_CHECK_EQUAL(signin.store->saves,1);
            BOOST_CHECK_EQUAL(signin.tokens,0);
            BOOST_CHECK_EQUAL(signin.answers,0);
            BOOST_CHECK(!signin.wrapper.session().isValid());
            BOOST_CHECK_EQUAL(signin.store->openTurns,1);

            signin.store->completeSave();

            BOOST_CHECK_EQUAL(signin.answers,1);
            BOOST_CHECK(!signin.error);
            BOOST_CHECK_EQUAL(signin.tokens,1);
            BOOST_CHECK(signin.wrapper.session().isValid());
            BOOST_CHECK_EQUAL(signin.store->stored,std::string{NextGeneration});
            BOOST_CHECK_EQUAL(signin.store->openTurns,0);
        }
    );
}

BOOST_AUTO_TEST_CASE(SignInV2WithoutStoredGeneration)
{
    eachSigninPlugin(
        [](std::shared_ptr<CryptPlugin>& plugin)
        {
            SignIn signin{plugin};
            signin.store->stored.clear();
            signin.refresh();

            BOOST_CHECK(!signin.error);
            BOOST_CHECK(signin.client.checkGeneration.empty());
            BOOST_CHECK(signin.client.credentialOk);
            BOOST_CHECK_EQUAL(signin.store->stored,std::string{NextGeneration});
        }
    );
}

BOOST_AUTO_TEST_CASE(NoNewGeneration)
{
    eachSigninPlugin(
        [](std::shared_ptr<CryptPlugin>& plugin)
        {
            SignIn signin{plugin};
            signin.client.newGeneration.clear();
            signin.refresh();

            BOOST_CHECK(!signin.error);
            BOOST_CHECK_EQUAL(signin.tokens,1);
            BOOST_CHECK_EQUAL(signin.store->saves,0);
            BOOST_CHECK_EQUAL(signin.store->stored,std::string{OldGeneration});
            BOOST_CHECK_EQUAL(signin.store->openTurns,0);
        }
    );
}

BOOST_AUTO_TEST_CASE(RefusedByServer)
{
    eachSigninPlugin(
        [](std::shared_ptr<CryptPlugin>& plugin)
        {
            SignIn signin{plugin};
            signin.client.refuseStatus="device_cloned";
            signin.refresh();

            BOOST_REQUIRE_EQUAL(signin.answers,1);
            BOOST_REQUIRE(signin.error.apiError()!=nullptr);
            BOOST_CHECK_EQUAL(std::string{signin.error.apiError()->status()},std::string{"device_cloned"});
            BOOST_CHECK(signin.wrapper.session().isAuthFailed());
            BOOST_CHECK_EQUAL(signin.tokens,0);
            BOOST_CHECK_EQUAL(signin.store->saves,0);
            BOOST_CHECK_EQUAL(signin.store->stored,std::string{OldGeneration});
            BOOST_CHECK_EQUAL(signin.store->openTurns,0);

            // latched: nothing is sent any more
            signin.refresh();
            BOOST_CHECK_EQUAL(signin.answers,2);
            BOOST_CHECK(static_cast<bool>(signin.error));
            BOOST_CHECK_EQUAL(signin.client.paths.size(),static_cast<size_t>(2));
        }
    );
}

BOOST_AUTO_TEST_CASE(WrongServerSignature)
{
    eachSigninPlugin(
        [](std::shared_ptr<CryptPlugin>& plugin)
        {
            SignIn signin{plugin};
            signin.client.breakSignature=true;
            signin.refresh();

            BOOST_REQUIRE_EQUAL(signin.answers,1);
            BOOST_CHECK(signin.failedWith(ClientServerError::AUTH_COMPLETION_FAILED));
            BOOST_CHECK(!signin.wrapper.session().isAuthFailed());
            BOOST_CHECK_EQUAL(signin.tokens,0);
            BOOST_CHECK_EQUAL(signin.store->saves,0);
            BOOST_CHECK_EQUAL(signin.store->openTurns,0);
        }
    );
}

BOOST_AUTO_TEST_CASE(GenerationNotRead)
{
    eachSigninPlugin(
        [](std::shared_ptr<CryptPlugin>& plugin)
        {
            SignIn signin{plugin};
            signin.store->failBegin=true;
            signin.refresh();

            BOOST_REQUIRE_EQUAL(signin.answers,1);
            BOOST_CHECK(signin.failedWith(ClientServerError::AUTH_PROCESSING_FAILED));
            // nothing was sent with an empty generation instead
            BOOST_CHECK_EQUAL(signin.client.paths.size(),static_cast<size_t>(1));
        }
    );
}

BOOST_AUTO_TEST_CASE(GenerationNotStored)
{
    eachSigninPlugin(
        [](std::shared_ptr<CryptPlugin>& plugin)
        {
            SignIn signin{plugin};
            signin.store->failSave=true;
            signin.refresh();

            BOOST_REQUIRE_EQUAL(signin.answers,1);
            BOOST_CHECK(signin.failedWith(ClientServerError::AUTH_PROCESSING_FAILED));
            BOOST_CHECK_EQUAL(signin.tokens,0);
            BOOST_CHECK(!signin.wrapper.session().isValid());
            BOOST_CHECK_EQUAL(signin.store->stored,std::string{OldGeneration});
            BOOST_CHECK_EQUAL(signin.store->openTurns,0);
        }
    );
}

BOOST_AUTO_TEST_CASE(ServerAnswersV1)
{
    eachSigninPlugin(
        [](std::shared_ptr<CryptPlugin>& plugin)
        {
            SignIn signin{plugin};
            signin.client.version=AUTH_PROTOCOL_HATN_SHARED_SECRET_VERSION;
            signin.refresh();

            BOOST_CHECK(!signin.error);
            BOOST_CHECK(signin.client.credentialOk);
            BOOST_CHECK_EQUAL(signin.tokens,1);
            BOOST_CHECK_EQUAL(signin.store->begins,0);
            BOOST_CHECK_EQUAL(signin.store->stored,std::string{OldGeneration});
        }
    );
}

BOOST_AUTO_TEST_CASE(WithoutStore)
{
    eachSigninPlugin(
        [](std::shared_ptr<CryptPlugin>& plugin)
        {
            SignIn signin{plugin,false};
            signin.client.version=AUTH_PROTOCOL_HATN_SHARED_SECRET_VERSION;
            signin.refresh();

            BOOST_CHECK(!signin.error);
            BOOST_CHECK(signin.client.offered.empty());
            BOOST_CHECK(signin.client.credentialOk);

            // a version that was not offered is refused, not left without an answer
            SignIn unoffered{plugin,false};
            unoffered.refresh();
            BOOST_REQUIRE_EQUAL(unoffered.answers,1);
            BOOST_REQUIRE(unoffered.error.apiError()!=nullptr);
            BOOST_CHECK_EQUAL(unoffered.error.apiError()->code(),
                              static_cast<int>(HATN_API_NAMESPACE::ApiAuthError::AUTH_NEGOTIATION_FAILED));
            BOOST_CHECK_EQUAL(unoffered.client.paths.size(),static_cast<size_t>(1));
        }
    );
}

BOOST_AUTO_TEST_SUITE_END()

}

}
