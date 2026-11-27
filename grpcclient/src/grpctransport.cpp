/*
    Copyright (c) 2024 - current, Evgeny Sidorov (decfile.com), All rights reserved.

    {{LICENSE}}
*/

/****************************************************************************/
/*

*/
/** @file grpcclient/grpctransport.сpp
  *
  */

#include <cstdlib>
#include <mutex>
#include <string>

#ifdef _WIN32
namespace {
    inline int hatn_setenv(const char* name, const char* value, int overwrite) {
        if (!overwrite && std::getenv(name)) return 0;
        return _putenv_s(name, value);
    }
}
#else
#  define hatn_setenv ::setenv
#endif

#include <chrono>

#include <grpcpp/grpcpp.h>
#include <grpcpp/generic/generic_stub.h>

#include <hatn/common/meta/enumint.h>
#include <hatn/network/networkerror.h>
#include <hatn/grpcclient/grpctransport.h>
#include <hatn/grpcclient/grpcproxy.h>

#include "grpctransport_p.h"

#include <hatn/grpcclient/ipp/grpctransport.ipp>

#include <hatn/dataunit/ipp/syntax.ipp>
#include <hatn/dataunit/ipp/wirebuf.ipp>

HATN_GRPCCLIENT_NAMESPACE_BEGIN

namespace api=HATN_API_NAMESPACE;
namespace network=HATN_NETWORK_NAMESPACE;

namespace {

// Enable gRPC C-core tracing from the environment so ping/keepalive/connectivity
// behavior can be inspected without a rebuild. Opt-in via HATN_GRPC_TRACE:
//   HATN_GRPC_TRACE=1            -> a sensible default set (keepalive + connectivity)
//   HATN_GRPC_TRACE=http_keepalive,subchannel,tcp   -> exactly these tracers
// HATN_GRPC_VERBOSITY overrides the log level (default DEBUG). These must be set
// before the first channel is created, hence we run this once in the transport ctor.
// overwrite=0: an explicitly exported GRPC_TRACE/GRPC_VERBOSITY always wins.
void initGrpcTraceFromEnv()
{
#if 1
    const char* trace=std::getenv("HATN_GRPC_TRACE");
    if (trace==nullptr || trace[0]=='\0')
    {
        return;
    }

    std::string traceVal{trace};
#else
    std::string traceVal{"1"};
#endif
    if (traceVal=="1" || traceVal=="on" || traceVal=="default")
    {
        traceVal="http_keepalive,connectivity_state,subchannel";
    }

    hatn_setenv("GRPC_TRACE",traceVal.c_str(),0);

    const char* verbosity=std::getenv("HATN_GRPC_VERBOSITY");
    hatn_setenv("GRPC_VERBOSITY",(verbosity!=nullptr && verbosity[0]!='\0') ? verbosity : "DEBUG",0);

    std::cout << "gRPC tracing enabled: GRPC_TRACE=" << std::getenv("GRPC_TRACE")
              << " GRPC_VERBOSITY=" << std::getenv("GRPC_VERBOSITY") << std::endl;
}

// Build gRPC channel credentials from a Router's TLS/insecure settings.
std::shared_ptr<grpc::ChannelCredentials> buildRouterCreds(const Router* router)
{
    if (router->isInsecure())
    {
        return grpc::InsecureChannelCredentials();
    }

    grpc::SslCredentialsOptions sslOpts;
    sslOpts.pem_root_certs = router->serverCerts();
    if (!router->clientPrivKey().empty())
    {
        sslOpts.pem_cert_chain = router->clientCertChain();
        sslOpts.pem_private_key = router->clientPrivKey();
    }
    return grpc::SslCredentials(sslOpts);
}

// Tell in the log that the environment names a proxy, and whether the channels to the address go through it.
// Silent if no proxy variable is set.
void logEnvProxy(const std::string& address, bool useEnvProxy)
{
    const auto proxy=envProxyInfo(useEnvProxy,address);
    if (proxy.variable.empty())
    {
        return;
    }

    HATN_CTX_INFO_RECORDS("grpc channel proxy",
                          {"target",address},
                          {"proxy_var",proxy.variable},
                          {"proxy",proxy.proxy},
                          {"no_proxy",proxy.noProxy},
                          {"use_env_proxy",proxy.useEnvProxy},
                          {"proxy_in_use",proxy.inUse()})
}

} // anonymous namespace

/*****************************GrpcTransport*********************************/

//--------------------------------------------------------------------------

GrpcTransport::GrpcTransport(
    common::ThreadQWithTaskContext* thread,
    const common::pmr::AllocatorFactory* factory
    ) : pimpl(std::make_shared<detail::GrpcTransport_p>())
{
    // Enable gRPC tracing from the environment once, before any channel is created.
    static std::once_flag grpcTraceOnce;
    std::call_once(grpcTraceOnce,initGrpcTraceFromEnv);

    pimpl->transport=this;
    pimpl->thread=thread;
    pimpl->factory=factory;
}

//--------------------------------------------------------------------------

void GrpcTransport::setName(std::string name)
{
    pimpl->name=std::move(name);
}

//--------------------------------------------------------------------------

const std::string& GrpcTransport::name() const
{
    return pimpl->name;
}

//--------------------------------------------------------------------------

void GrpcTransport::setRouter(common::SharedPtr<Router> router)
{
    pimpl->router=std::move(router);
    if (pimpl->router)
    {
        HATN_CTX_DEBUG_RECORDS(1,"GrpcTransport::setRouter",{"insecure",pimpl->router->isInsecure()})
        populateChannels();
        initChannels();
    }
    else
    {
        closeChannels();
    }
}

//--------------------------------------------------------------------------

void GrpcTransport::closeChannels()
{
    for (auto&& it: pimpl->channels)
    {
        it.second.close();
    }
    pimpl->defaultChannel.close();
}

//--------------------------------------------------------------------------

void GrpcTransport::updateNetworkState(bool disconnected)
{
    for (auto&& it: pimpl->channels)
    {
        it.second.updateNetworkState(disconnected);
    }
    pimpl->defaultChannel.updateNetworkState(disconnected);
}

//--------------------------------------------------------------------------

void GrpcTransport::updateForegroundState()
{
    updateNetworkState(false);
}

//--------------------------------------------------------------------------

void GrpcTransport::reconnect()
{
    if (!pimpl->router || pimpl->router->hosts().empty())
    {
        return;
    }

    HATN_CTX_DEBUG(1,"GrpcTransport::reconnect: rebuilding channels after network medium change")

    std::string address=pimpl->router->hosts().at(0).asString();
    logEnvProxy(address,config().fieldValue(grpc_config::use_env_proxy));
    auto creds=buildRouterCreds(pimpl->router.get());

    auto serverName=pimpl->router->serverName();

    // Close and re-init each priority channel so zombie sockets are replaced immediately.
    for (auto&& it: pimpl->channels)
    {
        it.second.close();
        it.second.init(this,address,creds,name(),serverName);
    }
    pimpl->defaultChannel.close();
    pimpl->defaultChannel.init(this,address,creds,name(),serverName);
}

//--------------------------------------------------------------------------

void GrpcTransport::suspend()
{
    HATN_CTX_DEBUG(1,"GrpcTransport::suspend: closing channels for background")
    closeChannels();
}

//--------------------------------------------------------------------------

void GrpcTransport::resume()
{
    if (!pimpl->router || pimpl->router->hosts().empty())
    {
        return;
    }

    HATN_CTX_DEBUG(1,"GrpcTransport::resume: rebuilding channels for foreground")
    initChannels();
}

//--------------------------------------------------------------------------

common::SharedPtr<Router> GrpcTransport::router() const
{
    return pimpl->router;
}

//--------------------------------------------------------------------------

bool GrpcTransport::canSend(HATN_API_NAMESPACE::Priority p) const
{
    auto channel=pimpl->channel(p);

    {
        common::MutexScopedLock l{channel->mutex};
        return channel->pendingRequests.size() < config().fieldValue(grpc_config::maximum_concurrent_calls);
    }
}

//--------------------------------------------------------------------------

Error GrpcTransport::loadLogConfig(
    const HATN_BASE_NAMESPACE::ConfigTree& configTree,
    const std::string& configPath,
    HATN_BASE_NAMESPACE::config_object::LogRecords& records,
    const HATN_BASE_NAMESPACE::config_object::LogSettings& settings
    )
{
    if (pimpl->router)
    {
        HATN_CTX_WARN("GrpcTransport::loadLogConfig must be called before router is set")
    }
    base::ConfigTreePath p{configPath};
    p.append(ConfigSection);
    auto ec=base::ConfigObject<grpc_config::type>::loadLogConfig(configTree,p,records,settings);
    HATN_CHECK_EC(ec)

    if (name().empty())
    {
        setName(std::string{config().fieldValue(grpc_config::user_agent)});
    }

    return OK;
}

//--------------------------------------------------------------------------

void GrpcTransport::populateChannels()
{
    // Structure-only step: create the map entries once, before any traffic exists. Must
    // not run again after that (see the declaration comment in grpctransport.h) since
    // pimpl->channels is read without synchronization from gRPC reactor/callback threads
    // (GrpcTransport_p::channel()), and mutating a std::map's structure concurrently with
    // an unsynchronized find() on it is undefined behavior.
    if (!pimpl->channels.empty())
    {
        return;
    }

    auto maxPriotity=static_cast<uint8_t>(api::Priority::Highest);
    for (size_t i=0;i<config().field(grpc_config::priority_channels).count();i++)
    {
        auto p=config().field(grpc_config::priority_channels).at(i);
        if (p<maxPriotity)
        {
            auto priority=static_cast<api::Priority>(p);
            pimpl->channels.emplace(std::piecewise_construct,std::forward_as_tuple(priority),
                                    std::forward_as_tuple());
        }
    }
}

//--------------------------------------------------------------------------

void GrpcTransport::initChannels()
{
    // construct server address from router
    //! @todo Use own resolver, currently only one DNS name is supported
    std::string address;
    if (pimpl->router->hosts().empty())
    {
        return;
    }
    address=pimpl->router->hosts().at(0).asString();
    logEnvProxy(address,config().fieldValue(grpc_config::use_env_proxy));

    auto creds=buildRouterCreds(pimpl->router.get());
    if (pimpl->router->isInsecure())
    {
        HATN_CTX_DEBUG(1,"use insecure channel for gRPC transport")
    }
    else
    {
        HATN_CTX_DEBUG(1,"use TLS channel for gRPC transport")
    }

    auto serverName=pimpl->router->serverName();

    // init priority channels. The map's structure was already populated by
    // populateChannels(); resume() calls only this method so it never mutates
    // pimpl->channels itself, only the PriorityChannel objects already in it.
    for (auto&& it: pimpl->channels)
    {
        it.second.init(this,address,creds,name(),serverName);
    }

    // init default priority channel
    pimpl->defaultChannel.init(this,address,creds,name(),serverName);
}

//--------------------------------------------------------------------------

void GrpcTransport::addMessageTypeMap(
        std::string pb,
        std::string du
    )
{
    pimpl->typeMap[std::move(pb)]=std::move(du);
}

//--------------------------------------------------------------------------

void detail::PriorityChannel::init(const GrpcTransport* cfg,
                                   const std::string& address,
                                   std::shared_ptr<grpc::ChannelCredentials> creds,
                                   const std::string& userAgent,
                                   const std::string& serverName)
{
    std::string configJson{cfg->config().fieldValue(grpc_config::config_json)};

    grpc::ChannelArguments args;
    args.SetUserAgentPrefix(userAgent);
    if (!configJson.empty())
    {
        args.SetServiceConfigJSON(configJson);
    }

    // Keepalive: send pings every keep_alive_period seconds to detect dead connections.
    args.SetInt(GRPC_ARG_KEEPALIVE_TIME_MS, cfg->config().fieldValue(grpc_config::keep_alive_period) * 1000);
    // Close if no ping response within keep_alive_timeout seconds.
    args.SetInt(GRPC_ARG_KEEPALIVE_TIMEOUT_MS, cfg->config().fieldValue(grpc_config::keep_alive_timeout) * 1000);
    // Allow pings even when there are no active calls (desktop only; mobile keeps false for battery).
    args.SetInt(GRPC_ARG_KEEPALIVE_PERMIT_WITHOUT_CALLS, cfg->config().fieldValue(grpc_config::keep_alive_without_calls) ? 1 : 0);
    // Allow unlimited pings on idle connections. gRPC default is 2, which stops pinging
    // after 2 unanswered pings and defeats the shorter keep_alive_period on idle channels.
    args.SetInt(GRPC_ARG_HTTP2_MAX_PINGS_WITHOUT_DATA, cfg->config().fieldValue(grpc_config::max_pings_without_data));
    // Lower the floor for keepalive pings on connections with no outgoing DATA frames.
    // The event stream half-closes its write side and never sends data again, so without
    // this arg gRPC's own floor overrides keep_alive_period and delays zombie-socket
    // detection by minutes. This only lowers a floor, it never raises the ping rate, so
    // it cannot trigger the server's too_many_pings enforcement on its own.
    args.SetInt(GRPC_ARG_HTTP2_MIN_SENT_PING_INTERVAL_WITHOUT_DATA_MS, cfg->config().fieldValue(grpc_config::min_sent_ping_interval_without_data_ms));
    // Cap reconnect backoff so the channel retries quickly after detecting a broken link.
    args.SetInt(GRPC_ARG_INITIAL_RECONNECT_BACKOFF_MS, cfg->config().fieldValue(grpc_config::initial_reconnect_backoff_ms));
    args.SetInt(GRPC_ARG_MAX_RECONNECT_BACKOFF_MS, cfg->config().fieldValue(grpc_config::max_reconnect_backoff_ms));

    // Keep this channel's subchannel out of gRPC's process-wide subchannel pool, so that
    // destroying the channel (suspend()/close()) deterministically tears down its subchannel
    // and socket instead of the pool keeping it alive for reuse by an equivalent channel.
    args.SetInt(GRPC_ARG_USE_LOCAL_SUBCHANNEL_POOL, 1);

    // The library reads a proxy from the environment on its own, see grpcproxy.h. Switch that off unless the
    // configuration asks for it.
    if (!cfg->config().fieldValue(grpc_config::use_env_proxy))
    {
        args.SetInt(GRPC_ARG_ENABLE_HTTP_PROXY, 0);
    }

    // Safety net: if a channel is ever left with no active calls (e.g. suspend() was missed),
    // drop its socket after this many idle ms instead of leaving it pinging indefinitely. 0
    // (desktop default) disables the arg.
    auto idleTimeoutMs=cfg->config().fieldValue(grpc_config::client_idle_timeout_ms);
    if (idleTimeoutMs!=0)
    {
        args.SetInt(GRPC_ARG_CLIENT_IDLE_TIMEOUT_MS, idleTimeoutMs);
    }

    if (!serverName.empty())
    {
        args.SetSslTargetNameOverride(serverName);
    }

    auto newChannel = grpc::CreateCustomChannel(address,creds,args);
    auto newStub = std::make_shared<grpc::GenericStub>(newChannel);

    // publish under the mutex so concurrent readers (sendUnaryImpl/sendStreamImpl on other
    // transport threads) never observe a half-written channel/stub pair during reconnect()/resume()
    {
        common::MutexScopedLock l{mutex};
        channel = std::move(newChannel);
        stub = std::move(newStub);
        // Clear the flag close() set (or the initial disconnected=false default), so a
        // channel rebuilt by reconnect()/resume() is not left permanently rejecting requests
        // with NETWORK_NOT_CONNECTED (see isDisconnected() and the callers in
        // sendUnaryImpl/sendStreamImpl). Callers that rebuild without an intervening
        // updateNetworkState(false) (e.g. AccountEnv's medium-switch handler -> reconnect())
        // otherwise have no other path that resets this.
        disconnected = false;
    }
}

//--------------------------------------------------------------------------

Result<clientapi::Response> detail::GrpcTransport_p::handleResponse(
        std::shared_ptr<grpc::ClientContext> context,
        grpc::Status status,
        const grpc::ByteBuffer& responseBuf,
        bool streamMessage,
        std::string messageType,
        common::ByteArrayShared messageData
    ) const
{
    clientapi::Response resp;
    std::string appStatus;
    std::string grpcCode;
    ErrorHeaders errorHeaders;

    if (messageData.isNull())
    {
        messageData=common::makeShared<common::ByteArray>();
        std::vector<grpc::Slice> slices;
        if (responseBuf.Dump(&slices).ok())
        {
            // copy response data
            for (const auto& slice : slices)
            {
                messageData->append(reinterpret_cast<const char*>(slice.begin()),slice.size());
            }
        }
    }

    if (!streamMessage)
    {
        auto handleHeaders=[&,this](const std::multimap<grpc::string_ref, grpc::string_ref>& metadata, std::string /*type*/)
        {
            auto respType=findHeader(metadata,transport->config().fieldValue(grpc_config::message_type_header));
            if (!respType.empty())
            {
                auto mappedRespType=mapMessageType(respType);
                resp.setMessageType(mappedRespType);
            }
            auto id=findHeader(metadata,transport->config().fieldValue(grpc_config::id_header));
            if (!id.empty())
            {
                resp.setId(id);
            }
            auto status=findHeader(metadata,transport->config().fieldValue(grpc_config::status_header));
            if (!status.empty())
            {
                appStatus=status;
            }
            auto code=findHeader(metadata,transport->config().fieldValue(grpc_config::grpc_code_header));
            if (!code.empty())
            {
                grpcCode=code;
            }
            // family/description/details/disposition/retry_after: merged across BOTH initial
            // and trailing metadata, same as status/grpc_code above - previously
            // family/description were re-read from initial metadata only, inside makeError
            // itself, so a server sending them only as trailers lost them entirely. See
            // whitemdesktop/docs/error-contract.md.
            auto family=findHeader(metadata,transport->config().fieldValue(grpc_config::error_family_header));
            if (!family.empty())
            {
                errorHeaders.family=family;
            }
            auto description=findHeader(metadata,transport->config().fieldValue(grpc_config::error_description_header));
            if (!description.empty())
            {
                errorHeaders.description=description;
            }
            auto details=findHeader(metadata,transport->config().fieldValue(grpc_config::error_details_header));
            if (!details.empty())
            {
                errorHeaders.details=details;
            }
            auto disposition=findHeader(metadata,transport->config().fieldValue(grpc_config::error_disposition_header));
            if (!disposition.empty())
            {
                errorHeaders.disposition=disposition;
            }
            auto retryAfter=findHeader(metadata,transport->config().fieldValue(grpc_config::error_retry_after_header));
            if (!retryAfter.empty())
            {
                errorHeaders.retryAfter=retryAfter;
            }
#if 0
            // dump response headers
            std::cout << "------HEADERS " << type << "---------" << std::endl;
            for (auto it = metadata.begin(); it != metadata.end(); ++it) {
                // Convert string_ref to std::string for printing
                std::cout << std::string(it->first.data(), it->first.size()) << ": "
                          << std::string(it->second.data(), it->second.size()) << std::endl;
            }
            std::cout << "-----------------" << std::endl;
#endif
        };

        handleHeaders(context->GetServerInitialMetadata(),"initial");
        handleHeaders(context->GetServerTrailingMetadata(),"trailing");
    }
    else
    {
        resp.setMessageType(std::move(messageType));
    }
    resp.setMessageData(messageData);

    // check status
    if (status.ok())
    {
        resp.setStatus(api::protocol::ResponseStatus::Success);
    }
    else
    {
        auto code=status.error_code();
        if (!grpcCode.empty())
        {
            int tmp = 0;
            auto [ptr, ec] = std::from_chars(grpcCode.data(), grpcCode.data() + grpcCode.size(), tmp);
            if (ec == std::errc())
            {
                code=static_cast<grpc::StatusCode>(tmp);
            }
        }

        resp.setStatus(apiStatus(code));

        if (resp.status()==HATN_API_NAMESPACE::ApiResponseStatus::AuthError)
        {
            // auth error not API error, it can be processed by client session
            return resp;
        }

        if (appStatus.empty())
        {
            // possibly network errors

            // The status message of a call that never got an answer is often just "Deadline Exceeded".
            // The debug string of the call keeps what the channel knew at that moment (resolver and
            // connection errors, the last attempted address), so it is appended to make the cause visible.
            std::string errorMessage=status.error_message();
            if (context)
            {
                const auto debugString=context->debug_error_string();
                if (!debugString.empty())
                {
                    errorMessage+=" [";
                    errorMessage+=debugString;
                    errorMessage+="]";
                }
            }

            auto nativeErr=std::make_shared<common::NativeError>(
                std::move(errorMessage),
                -status.error_code(),
                &api::ApiLibErrorCategory::getCategory()
                );

            // The server never reached evgo's handler at all (wrong/unimplemented method,
            // unavailable, deadline), so there is no x-hatn-status to build a real ApiError
            // from - but the bare gRPC status code alone is still enough to state SOME
            // disposition (UNIMPLEMENTED is always unsupported/terminal, for instance),
            // closing the legacy-server gap ("no files2 endpoints at all") described in
            // whitemdesktop/docs/error-contract.md without requiring any server-side change:
            // grpc-go answers an unregistered method with UNIMPLEMENTED before the request
            // ever reaches evgo. The outer code stays TRANSPORT_REQUEST_FAILED so existing
            // consumers keyed on it (e.g. synccontroller.cpp) are unaffected.
            auto disposition=dispositionFromGrpcCode(status.error_code());
            if (disposition!=common::ApiErrorDisposition::Unknown)
            {
                common::ApiError apiError;
                apiError.setDisposition(disposition);
                nativeErr->setApiError(std::move(apiError));
            }

            Error ec{
                api::ApiLibError::TRANSPORT_REQUEST_FAILED,
                std::move(nativeErr)
            };

            return ec;
        }

        auto apiError=makeError(
            code,
            std::move(appStatus),
            errorHeaders,
            resp.messageType(),
            messageData
        );
        resp.setError(std::move(apiError));
    }

    return resp;
}

//--------------------------------------------------------------------------

void GrpcTransport::sendUnaryImpl(
        api::Priority priority,
        uintptr_t reqAddr,
        std::string method,
        std::vector<std::pair<std::string,std::string>> metadata,
        common::ByteArrayShared message,
        std::function<void(Result<clientapi::Response>)> onResponse
    )
{
    auto channel=pimpl->channel(priority);
    if (channel->isDisconnected())
    {
        HATN_CTX_SCOPE_ERROR("network is disconnected")
        onResponse(network::networkError(network::NetworkError::NETWORK_NOT_CONNECTED));
        return;
    }

    // hold the stub alive for the duration of the call; a concurrent close()/reconnect()
    // can reset channel->stub, so copy it under the channel mutex and bail if the channel
    // has been torn down (close() does not set the disconnected flag).
    std::shared_ptr<grpc::GenericStub> stub;
    {
        common::MutexScopedLock l{channel->mutex};
        stub = channel->stub;
    }
    if (!stub)
    {
        HATN_CTX_SCOPE_ERROR("grpc channel not initialized")
        onResponse(network::networkError(network::NetworkError::NETWORK_NOT_CONNECTED));
        return;
    }

    // create context and register pending request
    auto context=channel->addRequest(reqAddr);

    // setup deadline and wait-for-ready; the millisecond value, when set, wins over the seconds one
    const bool waitForReady=config().fieldValue(grpc_config::wait_for_ready);
    uint64_t timeoutMs=config().fieldValue(grpc_config::unary_deadline_timeout_ms);
    if (timeoutMs==0)
    {
        timeoutMs=static_cast<uint64_t>(config().fieldValue(grpc_config::unary_deadline_timeout))*1000;
    }
    if (timeoutMs!=0)
    {
        context->set_wait_for_ready(waitForReady);
        std::chrono::system_clock::time_point deadline =
            std::chrono::system_clock::now() + std::chrono::milliseconds(static_cast<int64_t>(timeoutMs));
        context->set_deadline(deadline);
    }
    else if (!waitForReady)
    {
        // no deadline, but fail fast on a channel that is not connected; an explicit setting here
        // overrides waitForReady of the service config
        context->set_wait_for_ready(false);
    }

    // add metadata to context
    for (const auto& h : metadata)
    {
        context->AddMetadata(h.first,h.second);
    }

    // prepare request and response buffers
    grpc::Slice slice(message->data(),message->size());
    grpc::ByteBuffer requestBuf(&slice,1);
    auto responseBuf=std::make_shared<grpc::ByteBuffer>();

    grpc::StubOptions opt;

    // invoke unary call; the completion runs on a transport thread
    stub->UnaryCall(
        context.get(),
        method,
        opt,
        &requestBuf,
        responseBuf.get(),
        [pimpl=pimpl,priority,reqAddr,responseBuf,context,message,onResponse{std::move(onResponse)}](grpc::Status status) mutable
        {
            auto response=pimpl->handleResponse(
                context,
                status,
                *responseBuf
            );

            pimpl->channel(priority)->removeRequest(reqAddr);
            onResponse(std::move(response));
        }
    );
}

//--------------------------------------------------------------------------

void GrpcTransport::sendStreamImpl(
        api::Priority priority,
        uintptr_t reqAddr,
        std::string method,
        std::vector<std::pair<std::string,std::string>> metadata,
        common::ByteArrayShared message,
        clientapi::StreamChannel::ReadCb onMessage
    )
{
    auto channel=pimpl->channel(priority);
    if (channel->isDisconnected())
    {
        HATN_CTX_SCOPE_ERROR("network is disconnected")
        onMessage(network::networkError(network::NetworkError::NETWORK_NOT_CONNECTED),{});
        return;
    }

    // hold the stub alive for the duration of the call; a concurrent close()/reconnect()
    // can reset channel->stub, so copy it under the channel mutex and bail if the channel
    // has been torn down (close() does not set the disconnected flag).
    std::shared_ptr<grpc::GenericStub> stub;
    {
        common::MutexScopedLock l{channel->mutex};
        stub = channel->stub;
    }
    if (!stub)
    {
        HATN_CTX_SCOPE_ERROR("grpc channel not initialized")
        onMessage(network::networkError(network::NetworkError::NETWORK_NOT_CONNECTED),{});
        return;
    }

    // create stream (with its own context) and register it
    auto stream=channel->addStream(reqAddr,priority,pimpl);
    auto context=stream->context();

    // add metadata to context
    for (const auto& h : metadata)
    {
        context->AddMetadata(h.first,h.second);
    }

    // prepare request buffer
    grpc::Slice slice(message->data(),message->size());
    grpc::ByteBuffer requestBuf(&slice,1);

    grpc::StubOptions opt;

    // wrap the grpc-free read callback so the pending request is dropped on error
    auto cb=[pimpl=pimpl,priority,reqAddr,onMessage{std::move(onMessage)}](const Error& ec, clientapi::Response response) mutable
    {
        if (ec)
        {
            pimpl->channel(priority)->removeRequest(reqAddr);
        }
        onMessage(ec,std::move(response));
    };

    stub->PrepareBidiStreamingCall(context.get(),method,opt,stream.get());
    stream->startStream(&requestBuf,std::move(cb));
}

//--------------------------------------------------------------------------

void GrpcTransport::cancelRequestImpl(api::Priority priority, uintptr_t reqAddr)
{
    pimpl->channel(priority)->cancelRequest(reqAddr);
}

//--------------------------------------------------------------------------

HATN_GRPCCLIENT_NAMESPACE_END
