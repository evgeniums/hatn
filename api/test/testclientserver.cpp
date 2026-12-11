/*
    Copyright (c) 2020 - current, Evgeny Sidorov (decfile.com), All rights reserved.

    Distributed under the Boost Software License, Version 1.0. (See accompanying
    file LICENSE or copy at http://www.boost.org/LICENSE_1_0.txt)

*/

/****************************************************************************/
/*

*/
/** @file api/test/testclientserver.cpp
  */

/****************************************************************************/

#include <boost/test/unit_test.hpp>

#include "hatn_test_config.h"
#include <hatn/test/multithreadfixture.h>

#include <hatn/common/random.h>

#include <hatn/logcontext/streamlogger.h>

#include <hatn/dataunit/ipp/syntax.ipp>
#include <hatn/dataunit/ipp/wirebuf.ipp>
#include <hatn/dataunit/ipp/objectid.ipp>

#include <hatn/api/api.h>

#include <hatn/api/client/plaintcpconnection.h>
#include <hatn/api/client/plaintcprouter.h>
#include <hatn/api/client/rawtransportclient.h>
#include <hatn/api/client/session.h>
#include <hatn/api/client/serviceclient.h>

#include <hatn/api/server/plaintcpserver.h>
#include <hatn/api/server/servicerouter.h>
#include <hatn/api/server/servicedispatcher.h>
#include <hatn/api/server/connectionsstore.h>
#include <hatn/api/server/server.h>
#include <hatn/api/server/env.h>

#include <hatn/api/ipp/client.ipp>
#include <hatn/api/ipp/rawtransport.ipp>
#include <hatn/api/ipp/clientrequest.ipp>
#include <hatn/api/ipp/auth.ipp>
#include <hatn/api/ipp/message.ipp>
#include <hatn/api/ipp/methodauth.ipp>
#include <hatn/api/ipp/serverresponse.ipp>
#include <hatn/api/ipp/serverservice.ipp>
#include <hatn/api/ipp/session.ipp>
#include <hatn/api/ipp/makeapierror.ipp>

HATN_API_USING
HATN_COMMON_USING
HATN_LOGCONTEXT_USING
HATN_NETWORK_USING

/********************** TestEnv **************************/

struct TestEnv : public ::hatn::test::MultiThreadFixture
{
    TestEnv()
    {
    }

    ~TestEnv()
    {
    }

    TestEnv(const TestEnv&)=delete;
    TestEnv(TestEnv&&) =delete;
    TestEnv& operator=(const TestEnv&)=delete;
    TestEnv& operator=(TestEnv&&) =delete;
};

constexpr const uint32_t TcpPort=53852;

/********************** Messages **************************/

HDU_UNIT(service1_msg1,
    HDU_FIELD(field1,TYPE_UINT32,1)
    HDU_FIELD(field2,TYPE_STRING,2)
)

HDU_UNIT(service2_msg1,
    HDU_FIELD(field2,TYPE_UINT32,1)
    HDU_FIELD(field1,TYPE_STRING,2)
)

HDU_UNIT(service2_msg2,
    HDU_FIELD(f1,TYPE_UINT32,1)
    HDU_FIELD(f2,TYPE_STRING,2)
    HDU_FIELD(f3,TYPE_STRING,3)
)

/********************** Client **************************/

struct LogCtxTraits : public client::DefaultClientTraits
{
    using Context=LogCtxType;
};

using ClientType=client::RawTransportClient<client::PlainTcpRouter,client::SessionWrapper<client::SessionNoAuth,client::SessionNoAuthContext>,LogCtxTraits>;
using ClientCtxType=client::ClientContext<ClientType>;
HATN_TASK_CONTEXT_DECLARE(ClientType)
HATN_TASK_CONTEXT_DEFINE(ClientType,ClientType)

auto createClient(ThreadQWithTaskContext* thread)
{
    auto resolver=std::make_shared<client::IpHostResolver>(thread);
    std::vector<client::IpHostName> hosts;
    hosts.resize(1);
    hosts[0].name="localhost";
    hosts[0].port=TcpPort;
    hosts[0].ipVersion=IpVersion::V4;

    auto router=makeShared<client::PlainTcpRouter>(
            hosts,
            resolver,
            thread
        );

    auto cl=client::makeClientContext<client::ClientContext<ClientType>>(
                thread
            );
    cl->get<ClientType>().setRouter(std::move(router));
    return cl;
}

using ClientWithAuthType=client::ClientWithAuth<client::SessionWrapper<client::SessionNoAuth,client::SessionNoAuthContext>,client::ClientContext<ClientType>,ClientType>;
using ClientWithAuthCtxType=client::ClientWithAuthContext<ClientWithAuthType>;

HATN_TASK_CONTEXT_DECLARE(ClientWithAuthType)
HATN_TASK_CONTEXT_DEFINE(ClientWithAuthType)

template <typename SessionWrapperT>
auto createClientWithAuth(SharedPtr<ClientCtxType> clientCtx, SessionWrapperT session)
{
    auto scl=client::makeClientWithAuthContext<ClientWithAuthCtxType>(std::move(session),std::move(clientCtx));
    return scl;
}

/********************** Server **************************/

class Service1Method1Traits : public server::NoValidatorTraits
{
    public:

        using Request=server::Request<>;
        using Message=service1_msg1::managed;

        void exec(
            SharedPtr<server::RequestContext<server::Request<>>> request,
            server::RouteCb<server::Request<>> callback,
            SharedPtr<service1_msg1::managed> msg
            ) const
        {
            BOOST_TEST_MESSAGE(fmt::format("Service1 method1 exec: field1={}, field2={}",msg->fieldValue(service1_msg1::field1),msg->fieldValue(service1_msg1::field2)));

            auto& req=request->get<server::Request<>>();
            req.response.setSuccess();
            callback(std::move(request));
        }
};
class Service1Method1 : public server::ServiceMethodNV<Service1Method1Traits>
{
    public:

        using Base=server::ServiceMethodNV<Service1Method1Traits>;

        Service1Method1() : Base("service1_method1")
        {}
};
using Service1=server::ServerServiceV<server::ServiceSingleMethod<Service1Method1>>;

//---------------------------------------------------------------

class Service2Method1Traits : public server::NoValidatorTraits
{
    public:

        using Request=server::Request<>;
        using Message=service2_msg1::managed;

        void exec(
            SharedPtr<server::RequestContext<server::Request<>>> request,
            server::RouteCb<server::Request<>> callback,
            SharedPtr<service2_msg1::managed> msg
            ) const
        {
            BOOST_TEST_MESSAGE(fmt::format("Service2 method1 exec: field1={}, field2={}",msg->fieldValue(service2_msg1::field1),msg->fieldValue(service2_msg1::field2)));

            auto& req=request->get<server::Request<>>();
            req.response.setSuccess();
            callback(std::move(request));
        }
};
class Service2Method1 : public server::ServiceMethodV<server::ServiceMethodT<Service2Method1Traits>>
{
    public:

        using Base=server::ServiceMethodV<server::ServiceMethodT<Service2Method1Traits>>;

        Service2Method1() : Base("service2_method1")
        {}
};

class Service2Method2Traits : public server::NoValidatorTraits
{
    public:

        using Request=server::Request<>;
        using Message=service2_msg2::managed;

        void exec(
            SharedPtr<server::RequestContext<server::Request<>>> request,
            server::RouteCb<server::Request<>> callback,
            SharedPtr<service2_msg2::managed> msg
            ) const
        {
            BOOST_TEST_MESSAGE(fmt::format("Service2 method2 exec: f1={}, f2={}, f3={}",msg->fieldValue(service2_msg2::f1),msg->fieldValue(service2_msg2::f2),msg->fieldValue(service2_msg2::f3)));

            auto& req=request->get<server::Request<>>();
            req.response.setSuccess();
            callback(std::move(request));
        }
};
class Service2Method2 : public server::ServiceMethodV<server::ServiceMethodT<Service2Method2Traits>>
{
public:

    using Base=server::ServiceMethodV<server::ServiceMethodT<Service2Method2Traits>>;

    Service2Method2() : Base("service2_method2")
    {}
};

using Service2=server::ServerServiceV<server::ServiceMultipleMethods<>>;

//---------------------------------------------------------------

auto createServer(ThreadQWithTaskContext* thread, std::map<std::string,SharedPtr<server::PlainTcpConnectionContext>>& connections)
{
    auto serviceRouter=std::make_shared<server::ServiceRouter<>>();
    auto service1Method1=std::make_shared<Service1Method1>();
    std::ignore=service1Method1;
    auto service1=std::make_shared<Service1>("service1");
    serviceRouter->registerLocalService(std::move(service1));
    server::ServiceMultipleMethods<> serv2;
    auto service2Method1=std::make_shared<Service2Method1>();
    auto service2Method2=std::make_shared<Service2Method2>();
    serv2.registerMethods({service2Method1,service2Method2});
    auto service2=std::make_shared<Service2>("service2",std::move(serv2));
    serviceRouter->registerLocalService(std::move(service2));

    using dispatcherType=server::ServiceDispatcher<>;
    auto dispatcher=std::make_shared<dispatcherType>(serviceRouter);
    using connectionsStoreType=server::ConnectionsStore<server::PlainTcpConnectionContext,server::PlainTcpConnection>;
    auto connectionsStore=std::make_shared<connectionsStoreType>();

    auto server=std::make_shared<server::Server<connectionsStoreType,dispatcherType>>(std::move(connectionsStore),std::move(dispatcher));

    auto onNewTcpConnection=[server,&connections](SharedPtr<server::PlainTcpConnectionContext> connectionCtx, const Error& ec, auto cb)
    {
        BOOST_TEST_MESSAGE(fmt::format("onNewTcpConnection: {}/{}",ec.code(),ec.message()));
        if (!ec)
        {
            connections[std::string{connectionCtx->id()}]=connectionCtx;

            auto& connection=connectionCtx->get<server::PlainTcpConnection>();
            server->handleNewConnection(connectionCtx,connection,cb);
        }
    };

    auto streamLogHandler=std::make_shared<HATN_LOGCONTEXT_NAMESPACE::StreamLogHandler>();

    auto appEnv=HATN_COMMON_NAMESPACE::makeEnvType<HATN_APP_NAMESPACE::AppEnv>(
        HATN_COMMON_NAMESPACE::subcontexts(
            HATN_COMMON_NAMESPACE::subcontext(),
            HATN_COMMON_NAMESPACE::subcontext(thread),
            HATN_COMMON_NAMESPACE::subcontext(streamLogHandler),
            HATN_COMMON_NAMESPACE::subcontext(),
            HATN_COMMON_NAMESPACE::subcontext(),
            HATN_COMMON_NAMESPACE::subcontext(),
            HATN_COMMON_NAMESPACE::subcontext()
        )
    );
    auto serverEnv=HATN_COMMON_NAMESPACE::makeEnvType<server::BasicEnv>();
    serverEnv->setEmbeddedEnv(appEnv);
    serverEnv->get<server::Logger>().logger()->setModuleLevel("tcpserver",HATN_LOGCONTEXT_NAMESPACE::LogLevel::Details);

    auto tcpServerCtx=server::makePlainTcpServerContext(thread,"tcpserver");
    auto& tcpServer=tcpServerCtx->get<server::PlainTcpServer>();
    tcpServer.setEnv(serverEnv);
    tcpServer.setConnectionHandler(onNewTcpConnection);
    asio::IpEndpoint serverEp{"127.0.0.1",TcpPort};
    auto ec=tcpServer.run(tcpServerCtx,serverEp);
    if (ec)
    {
        BOOST_TEST_MESSAGE(fmt::format("failed to listen: {}/{}",ec.code(),ec.message()));
    }
    BOOST_REQUIRE(!ec);

    return std::make_pair(server,tcpServerCtx);
}

/********************** Tests **************************/

BOOST_AUTO_TEST_SUITE(TestClientServer)

BOOST_FIXTURE_TEST_CASE(CreateClient,TestEnv)
{
    createThreads(2);
    auto workThread=threadWithContextTask(1);

    std::ignore=createClient(workThread.get());

    BOOST_CHECK(true);
}

BOOST_FIXTURE_TEST_CASE(CreateServer,TestEnv)
{
    createThreads(2);
    auto workThread=threadWithContextTask(1);

    std::map<std::string,SharedPtr<server::PlainTcpConnectionContext>> connections;
    std::ignore=createServer(workThread.get(),connections);

    BOOST_CHECK(true);
}

BOOST_FIXTURE_TEST_CASE(TestMapVars,TestEnv)
{
    auto ctx=HATN_LOGCONTEXT_NAMESPACE::makeLogCtx();
    auto& logCtx=ctx->get<HATN_LOGCONTEXT_NAMESPACE::Context>();
    logCtx.setGlobalVar("mthd","method1");
    logCtx.setGlobalVar("req","request1");
    logCtx.setGlobalVar("srv","service1");
    logCtx.setGlobalVar("typ","type1");
    logCtx.setGlobalVar("tpc","topic1");
    ByteArray buf;
    for (auto&& it: logCtx.globalVars())
    {
        TextLogFormatterBase::appendRecord(buf,it);
    }
    std::cout << "Vars1:" << buf.stringView() << std::endl;

    FlatMap<FixedByteArray<16>,std::string> m;
    m.emplace("mthd","method1");
    m.emplace("req","request1");
    m.emplace("srv","service1");
    m.emplace("typ","type1");
    m.emplace("tpc","topic1");
    m.emplace("req","request2");
    std::cout<<"Vars2: ";
    for (auto&& it: m)
    {
        std::cout << it.first.stringView() << "=\"" << it.second << "\" ";
    }
    std::cout << std::endl;
}

BOOST_FIXTURE_TEST_CASE(TestExec,TestEnv)
{
    createThreads(2);
    auto serverThread=threadWithContextTask(0);
    auto clientThread=threadWithContextTask(1);

    std::map<std::string,SharedPtr<server::PlainTcpConnectionContext>> connections;
    auto server=createServer(serverThread.get(),connections);

    auto session=client::makeSessionNoAuthContext();
    auto client=createClient(clientThread.get());
    auto clientWithAuth=createClientWithAuth(client,session);

    auto service1Client=makeShared<client::ServiceClient<ClientWithAuthCtxType,ClientWithAuthType>>("service1",clientWithAuth);
    auto service2Client=makeShared<client::ServiceClient<ClientWithAuthCtxType,ClientWithAuthType>>("service2",clientWithAuth);

    serverThread->start();
    clientThread->start();

    // exec() keeps a reference to the method until the request is done, so the methods live in the test body
    Method service1Method1{"service1_method1"};
    Method service2Method1{"service2_method1"};
    Method service2Method2{"service2_method2"};

    auto invokeTask1=[service1Client,&service1Method1]()
    {
        auto cb=[](auto ctx, const Error& ec, auto response)
        {
            HATN_TEST_MESSAGE_TS(fmt::format("invokeTask1 cb, ec: {}/{}",ec.value(),ec.message()));
            BOOST_CHECK(!ec);
        };

        auto ctx=makeLogCtx();
        service1_msg1::type msg;
        msg.setFieldValue(service1_msg1::field1,100);
        msg.setFieldValue(service1_msg1::field2,"hello world!");
        Message msgData;
        auto ec=msgData.setContent(msg);
        BOOST_CHECK(!ec);
        auto execEc1=service1Client->exec(
            ctx,
            cb,
            service1Method1,
            std::move(msgData),
            "topic1"
        );
        BOOST_CHECK(!execEc1);
    };
    auto invokeTasks=[service2Client,invokeTask1,&service2Method1,&service2Method2]()
    {
        invokeTask1();

        auto cb2=[](auto ctx, const Error& ec, auto response)
        {
            HATN_TEST_MESSAGE_TS(fmt::format("invokeTasks cb2, ec: {}/{}",ec.value(),ec.message()));
            BOOST_CHECK(!ec);
        };
        auto cb3=[](auto ctx, const Error& ec, auto response)
        {
            HATN_TEST_MESSAGE_TS(fmt::format("invokeTasks cb3, ec: {}/{}",ec.value(),ec.message()));
            BOOST_CHECK(!ec);
        };

        auto ctx2=makeLogCtx();
        service2_msg1::type msg2;
        msg2.setFieldValue(service2_msg1::field2,200);
        msg2.setFieldValue(service2_msg1::field1,"Hi!");
        auto execEc2=service2Client->exec(
            ctx2,
            cb2,
            service2Method1,
            msg2,
            "topic1"
            );
        BOOST_CHECK(!execEc2);

        auto ctx3=makeLogCtx();
        service2_msg2::type msg3;
        msg3.setFieldValue(service2_msg2::f1,300);
        msg3.setFieldValue(service2_msg2::f2,"It is service2_msg2::f2");
        msg3.setFieldValue(service2_msg2::f3,"It is service2_msg2::f3");
        auto execEc3=service2Client->exec(
            ctx3,
            cb3,
            service2Method2,
            msg3,
            "topic1"
            );
        BOOST_CHECK(!execEc3);
    };

    clientThread->execAsync(invokeTasks);

    int secs=3;
    BOOST_TEST_MESSAGE(fmt::format("Running test for {} seconds",secs));
    exec(secs);

    serverThread->stop();
    clientThread->stop();

    BOOST_CHECK(true);
}

BOOST_AUTO_TEST_SUITE_END()

