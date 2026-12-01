/*
    Copyright (c) 2020 - current, Evgeny Sidorov (decfile.com), All rights reserved.

    Distributed under the Boost Software License, Version 1.0. (See accompanying
    file LICENSE or copy at http://www.boost.org/LICENSE_1_0.txt)

*/

/****************************************************************************/
/*

*/
/** @file clientapp/mobileapp.cpp
  *
  */

#include <hatn/common/thread.h>
#include <hatn/common/datetime.h>
#include <hatn/common/meta/enumint.h>

// before any rapidjson header: it fixes the size type of rapidjson
#include <hatn/dataunit/rapidjsonstream.h>
#include <rapidjson/stringbuffer.h>
#include <rapidjson/writer.h>

#include <hatn/dataunit/wirebufsolid.h>
#include <hatn/dataunit/syntax.h>
#include <hatn/dataunit/ipp/syntax.ipp>

#include <hatn/base/configobject.h>
#include <hatn/base/configtreejson.h>

#include <hatn/logcontext/contextlogger.h>
#include <hatn/logcontext/logconfigrecords.h>

#include <hatn/app/appenv.h>
#include <hatn/app/app.h>

#include <hatn/clientserver/cacheoptions.h>

#include <hatn/clientapp/clientbridge.h>
#include <hatn/clientapp/clientapp.h>
#include <hatn/clientapp/clientappfilesettings.h>
#include <hatn/clientapp/eventdispatcher.h>
#include <hatn/clientapp/mobileplatformcontext.h>
#include <hatn/clientapp/testservicedb.h>
#include <hatn/clientapp/mobileapp.h>
#include <hatn/clientapp/mobileusererror.h>
#include <hatn/clientapp/mobileserializer.h>
#include <hatn/clientapp/eventdispatcher.h>
#include <hatn/clientapp/clientappsettings.h>
#include <hatn/clientapp/lockingcontroller.h>

#include <hatn/common/logger.h>
#include <hatn/common/loggermoduleimp.h>

HATN_LOG_MODULE_DECLARE_EXP(mobileapp,HATN_CLIENTAPP_EXPORT)
HATN_LOG_MODULE_INIT(mobileapp,HATN_CLIENTAPP_EXPORT)

HATN_CLIENTAPP_MOBILE_NAMESPACE_BEGIN

HATN_CLIENT_SERVER_USING

//-----------------------------------------------------------------------------

namespace {

UserErrorMapper& userErrorMapperInstance()
{
    // Function-local static avoids static-init-order hazards; default is a no-op so hatn
    // behaves exactly as before this hook existed until an app installs a real mapper.
    static UserErrorMapper mapper=[](const HATN_NAMESPACE::Error&, lib::string_view, lib::string_view, Error&)
    {
    };
    return mapper;
}

} // anonymous namespace

//-----------------------------------------------------------------------------

namespace {

MobileMessageSerializer& mobileMessageSerializerInstance()
{
    // Same shape as userErrorMapperInstance(): a no-op default keeps the plain Unit::toString()
    // output until an app installs a hook.
    static MobileMessageSerializer serializer=[](const std::string&, HATN_DATAUNIT_NAMESPACE::Unit&, std::string&)
    {
        return false;
    };
    return serializer;
}

} // anonymous namespace

//-----------------------------------------------------------------------------

void setMobileMessageSerializer(MobileMessageSerializer serializer)
{
    mobileMessageSerializerInstance()=std::move(serializer);
}

//-----------------------------------------------------------------------------

std::string serializeMobileMessage(const std::string& messageTypeName, HATN_DATAUNIT_NAMESPACE::Unit& unit)
{
    std::string json;
    if (mobileMessageSerializerInstance()(messageTypeName,unit,json))
    {
        return json;
    }
    return unit.toString();
}

//-----------------------------------------------------------------------------

std::string serializeMobileParameters(const std::map<std::string,std::string>& parameters)
{
    if (parameters.empty())
    {
        return std::string{};
    }

    rapidjson::StringBuffer buffer;
    rapidjson::Writer<rapidjson::StringBuffer> writer{buffer};
    writer.StartObject();
    for (const auto& parameter : parameters)
    {
        writer.Key(parameter.first.data(),parameter.first.size());
        writer.String(parameter.second.data(),parameter.second.size());
    }
    writer.EndObject();
    return std::string{buffer.GetString(),buffer.GetSize()};
}

//-----------------------------------------------------------------------------

void setUserErrorMapper(UserErrorMapper mapper)
{
    userErrorMapperInstance()=std::move(mapper);
}

//-----------------------------------------------------------------------------

void fillError(Error& out, const HATN_NAMESPACE::Error& ec, lib::string_view service, lib::string_view method)
{
    if (ec)
    {
        out.code=ec.code();
        out.codeString=ec.codeString();
        out.message=ec.message();
    }
    else
    {
        out.code=0;
        out.codeString.clear();
        out.message.clear();
    }
    out.userCode=0;
    out.disposition=common::ApiErrorDisposition::Unknown;
    out.retryAfter=0;
    out.userParams.clear();
    out.errorCode.clear();
    out.errorCause.clear();
    out.serverFamily.clear();
    out.serverCode.clear();
    if (ec)
    {
        const auto* apiError=ec.apiError();
        if (apiError!=nullptr && !apiError->stringCode().empty())
        {
            out.serverFamily=apiError->family();
            out.serverCode=apiError->stringCode();
        }
    }
    userErrorMapperInstance()(ec,service,method,out);
}

//-----------------------------------------------------------------------------

class MobileApp_p
{
    public:

        MobileApp_p(std::shared_ptr<HATN_CLIENTAPP_NAMESPACE::ClientApp> app)
            : app(std::move(app)),
              lockingBridge(this->app.get())
        {}

        std::shared_ptr<HATN_CLIENTAPP_NAMESPACE::ClientApp> app;
        MobilePlatformContext* platformCtx=nullptr;

        LockingBridge lockingBridge;
};

//-----------------------------------------------------------------------------

MobileApp::MobileApp(std::shared_ptr<HATN_CLIENTAPP_NAMESPACE::ClientApp> app) : pimpl(std::make_unique<MobileApp_p>(std::move(app)))
{
    HATN_COMMON_NAMESPACE::Thread::setMainThread(std::make_shared<HATN_COMMON_NAMESPACE::Thread>("main",false));
}

//-----------------------------------------------------------------------------

MobileApp::~MobileApp()
{
    HATN_COMMON_NAMESPACE::Thread::releaseMainThread();
}

//-----------------------------------------------------------------------------

int MobileApp::init(MobilePlatformContext* platformCtx, std::string configFile, std::string dataDir)
{
    if (dataDir.empty())
    {
        dataDir=std::filesystem::current_path().string();
    }

    // set application folder
    pimpl->app->app().setAppDataFolder(std::move(dataDir));

    // [reloaf app config
    auto ec=pimpl->app->preloadConfig();
    if (ec)
    {
        return -1;
    }

    // load configuration file
    ec=pimpl->app->app().loadConfigFile(configFile);
    if (ec)
    {
        return -2;
    }

    // init platform context
    auto ret=platformCtx->init(this);
    if (ret!=0)
    {
        return -3;
    }
    pimpl->platformCtx=platformCtx;

    // init app
    ec=pimpl->app->init();
    if (ec)
    {
        close();
        return -4;
    }

    // set default env of client bridge
    pimpl->app->bridge().setDefaultEnv(pimpl->app->app().env());

    // init database
    ec=pimpl->app->initDb();
    if (ec)
    {
        close();
        return -5;
    }

    // init bridge
    ec=pimpl->app->initBridge();
    if (ec)
    {
        close();
        return -6;
    }

    // log info
    HATN_CTX_INFO_RECORDS_M("***** RUNNING MOBILE APP ******",HLOG_MODULE(mobileapp),{"name",pimpl->app->app().appName().displayName})

    // init tests if applicable
    ec=pimpl->app->initTests();
    if (ec)
    {
        close();
        return -8;
    }

    // done
    return 0;
}

//-----------------------------------------------------------------------------

int MobileApp::close()
{
    auto ec=pimpl->app->closeData();
    if (ec)
    {
        HATN_CTX_ERROR(ec,"failed to close data in client app")
    }

    pimpl->app->app().close();

    if (pimpl->platformCtx)
    {
        auto ret=pimpl->platformCtx->close();
        if (ret!=0)
        {
            return ret;
        }
    }
    return 0;
}

//-----------------------------------------------------------------------------

void MobileApp::exec(
        const std::string& service,
        const std::string& method,
        Request request,
        Callback callback
    )
{
    HATN_CTX_SCOPE("mobileapp::exec")

    HATN_CLIENTAPP_NAMESPACE::Request req{
        std::move(request.envId),
        std::move(request.topic),
        std::move(request.messageTypeName)
    };
    req.confirmation=std::move(request.confirmation);
    req.subject=std::move(request.subject);

    req.cacheOptions->cache_in_db_ttl(request.cacheDbTtl);
    if (common::isEnumBitSet(request.cacheOptions,CacheOptionFlag::SetCacheInDb))
    {
        req.cacheOptions->setCacheInDb(common::isEnumBitSet(request.cacheOptions,CacheOptionFlag::CacheInDbOn));
    }
    if (common::isEnumBitSet(request.cacheOptions,CacheOptionFlag::SetCacheInMem))
    {
        req.cacheOptions->setCacheInMem(common::isEnumBitSet(request.cacheOptions,CacheOptionFlag::CacheInMemOn));
    }
    if (common::isEnumBitSet(request.cacheOptions,CacheOptionFlag::SetCacheDataInDb))
    {
        req.cacheOptions->setCacheDataInDb(common::isEnumBitSet(request.cacheOptions,CacheOptionFlag::CacheDataInDbOn));
    }
    if (common::isEnumBitSet(request.cacheOptions,CacheOptionFlag::SetTouchDb))
    {
        req.cacheOptions->setTouchDb(common::isEnumBitSet(request.cacheOptions,CacheOptionFlag::TouchDbOn));
    }
    if (common::isEnumBitSet(request.cacheOptions,CacheOptionFlag::SetSkip))
    {
        req.cacheOptions->setSkip(common::isEnumBitSet(request.cacheOptions,CacheOptionFlag::SkipOn));
    }
    if (common::isEnumBitSet(request.cacheOptions,CacheOptionFlag::SetSaveLocalData))
    {
        req.cacheOptions->setSaveLocal(common::isEnumBitSet(request.cacheOptions,CacheOptionFlag::SaveLocalDataOn));
    }

    HATN_CTX_DEBUG_RECORDS(100,"JSON content",{"msg_type",req.messageTypeName},{"msg_json",request.messageJson})

    // make message
    if (req.messageTypeName!="")
    {
        auto msgR=pimpl->app->bridge().makeMessage(service,req.messageTypeName,request.messageJson,method);
        if (msgR)
        {
            HATN_CTX_ERROR_RECORDS(msgR.error(),"failed to make message",{"bridge_srv",service},{"bridge_mthd",method})
            Error err;
            fillError(err,msgR.error(),service,method);
            callback(std::move(err),Response{});
            return;
        }
        req.message=msgR.takeValue();
    }

    // copy buffers
    req.buffers.reserve(request.buffers.size());
    for (auto&& buffer : request.buffers)
    {
        req.buffers.emplace_back(common::makeShared<common::ByteArray>(buffer.data(),buffer.size()));
    }

    // prepare callback
    auto cb=[callback,method,service](const HATN_NAMESPACE::Error& ec, HATN_CLIENTAPP_NAMESPACE::Response resp)
    {
        HATN_CTX_SCOPE("mobileappcb")
        if (ec)
        {
            HATN_CTX_PUSH_VAR("err",ec.codeString())
            HATN_CTX_PUSH_VAR("err_msg",ec.message())
            HATN_CTX_DEBUG(0,"failed",HLOG_MODULE(mobileapp))
        }
        else
        {
            HATN_CTX_DEBUG(0,"success",HLOG_MODULE(mobileapp))
        }
        Response response{
          std::move(resp.envId),
          std::move(resp.topic),
          std::move(resp.messageTypeName)
        };
        response.confirmation=std::move(resp.confirmation);
        if (resp.message)
        {
            response.messageJson=serializeMobileMessage(response.messageTypeName,*resp.message.get());
        }
        if (!resp.buffers.empty())
        {
            response.buffers.reserve(resp.buffers.size());
            for (auto&& buffer : resp.buffers)
            {
                if (buffer)
                {
                    response.buffers.emplace_back(buffer->data(),buffer->size());
                }
            }
        }

        Error err;
        fillError(err,ec,service,method);
        callback(std::move(err),std::move(response));
    };

    // invoke
    pimpl->app->bridge().exec(service,method,std::move(req),std::move(cb));
}

//-----------------------------------------------------------------------------

size_t MobileApp::subscribeEvent(
    EventHandler handler,
    EventKey key_
)
{
    HATN_CTX_SCOPE("mobileapp::subscribeevent")
    HATN_CTX_SCOPE_PUSH("event_category",key_.category)
    HATN_CTX_SCOPE_PUSH("event",key_.event)
    HATN_CTX_SCOPE_PUSH("event_env",key_.envId)
    HATN_CTX_SCOPE_PUSH("event_topic",key_.topic)
    HATN_CTX_SCOPE_PUSH("event_oid",key_.oid)
    HATN_CTX_SCOPE_PUSH("event_subоect",key_.subject)

    HATN_CLIENTAPP_NAMESPACE::EventKey key{
        std::move(key_.category),
        std::move(key_.event),
        std::move(key_.envId),
        std::move(key_.topic),
        std::move(key_.oid),
        std::move(key_.subject)
    };

    HATN_CTX_DEBUG_RECORDS(1,"selectors",{"selector0",*key.selectors().at(0)})

    auto hndlr=[handler=std::move(handler)](common::SharedPtr<HATN_APP_NAMESPACE::AppEnv> env,
                                            common::SharedPtr<Context>,
                                            std::shared_ptr<HATN_CLIENTAPP_NAMESPACE::Event> event)
    {
        HATN_CTX_SCOPE("eventhandler")

        Event ntfcn;
        //! @todo optimization: use references for similar fields instead of copying
        ntfcn.category=event->category;
        ntfcn.event=event->event;
        ntfcn.topic=event->topic;
        ntfcn.oid=event->oid;
        ntfcn.subject=event->subject;
        ntfcn.genericParameter=event->genericParameter;
        ntfcn.parametersJson=serializeMobileParameters(event->parameters);
        if (env)
        {
            ntfcn.envId=env->name();
        }
        ntfcn.messageTypeName=event->messageTypeName;
        if (event->message)
        {
            ntfcn.messageJson=serializeMobileMessage(ntfcn.messageTypeName,*event->message.get());
        }
        if (!event->buffers.empty())
        {
            ntfcn.buffers.reserve(event->buffers.size());
            for (auto&& buffer : event->buffers)
            {
                if (buffer)
                {
                    ntfcn.buffers.emplace_back(buffer->data(),buffer->size());
                }
            }
        }

        handler(ntfcn);
    };
    return pimpl->app->eventDispatcher().subscribe(std::move(hndlr),std::move(key));
}

//-----------------------------------------------------------------------------

void MobileApp::unsubscribeEvent(size_t id)
{

    return pimpl->app->eventDispatcher().unsubscribe(id);
}

//-----------------------------------------------------------------------------

std::vector<std::string> MobileApp::listLogFiles() const
{
    return pimpl->app->app().listLogFiles();
}

//-----------------------------------------------------------------------------

int MobileApp::getAppConfig(
        const std::string key,
        std::string& jsonValue,
        Error& error
    )
{
    if (!pimpl->app->app().configTree().isSet(key,true))
    {
        auto ec=clientAppError(ClientAppError::APPLICATION_CONFIG_NOT_SET);
        fillError(error,ec);
        return ec.code();
    }

    HATN_BASE_NAMESPACE::ConfigTreeJson serializer;
    auto r=serializer.serialize(pimpl->app->app().configTree(),key);
    if (r)
    {
        fillError(error,r.error());
        return r.error().code();
    }
    jsonValue=r.value();
    return 0;
}

//-----------------------------------------------------------------------------

int MobileApp::getAppSetting(
        const std::string key,
        std::string& jsonValue,
        Error& error
    )
{
    common::MutexScopedLock l{pimpl->app->appSettings()->mutex()};

    if (!pimpl->app->appSettings()->configTree().isSet(key,true))
    {
        auto ec=clientAppError(ClientAppError::APPLICATION_SETTING_NOT_SET);
        fillError(error,ec);
        return ec.code();
    }

    HATN_BASE_NAMESPACE::ConfigTreeJson serializer;
    auto r=serializer.serialize(pimpl->app->appSettings()->configTree(),key);
    if (r)
    {
        fillError(error,r.error());
        return r.error().code();
    }
    jsonValue=r.value();
    return 0;
}

//-----------------------------------------------------------------------------

int MobileApp::getFileSetting(
        const std::string key,
        std::string& jsonValue,
        Error& error
    )
{
    auto r=pimpl->app->fileSettings().getJson(key);
    if (r)
    {
        fillError(error,r.error());
        return r.error().code();
    }
    jsonValue=r.value();
    return 0;
}

//-----------------------------------------------------------------------------

int MobileApp::setFileSetting(
        const std::string key,
        const std::string& jsonValue,
        Error& error
    )
{
    // the section is the first component of the dotted key, so that a subscriber of a section hears this write
    auto ec=pimpl->app->fileSettings().setJson(key,jsonValue,HATN_CLIENTAPP_NAMESPACE::ClientAppFileSettings::sectionOfKey(key));
    if (ec)
    {
        fillError(error,ec);
        return ec.code();
    }
    return 0;
}

//-----------------------------------------------------------------------------

namespace {

template <typename T>
int doGetFileSetting(HATN_CLIENTAPP_NAMESPACE::ClientAppFileSettings& fs, const std::string& key, T& value, Error& error)
{
    HATN_COMMON_NAMESPACE::Error ec;
    value=fs.template getAs<T>(key,ec);
    if (ec)
    {
        fillError(error,ec);
        return ec.code();
    }
    return 0;
}

template <typename T>
int doSetFileSetting(HATN_CLIENTAPP_NAMESPACE::ClientAppFileSettings& fs, const std::string& key, T value, Error& error)
{
    // the section is the first component of the dotted key, so that a subscriber of a section hears this write
    auto ec=fs.set(key,std::move(value),HATN_CLIENTAPP_NAMESPACE::ClientAppFileSettings::sectionOfKey(key));
    if (ec)
    {
        fillError(error,ec);
        return ec.code();
    }
    return 0;
}

} // namespace

int MobileApp::getFileSettingString(const std::string key, std::string& value, Error& error)
{
    return doGetFileSetting(pimpl->app->fileSettings(),key,value,error);
}

int MobileApp::getFileSettingInt(const std::string key, int64_t& value, Error& error)
{
    return doGetFileSetting(pimpl->app->fileSettings(),key,value,error);
}

int MobileApp::getFileSettingUInt(const std::string key, uint64_t& value, Error& error)
{
    return doGetFileSetting(pimpl->app->fileSettings(),key,value,error);
}

int MobileApp::getFileSettingBool(const std::string key, bool& value, Error& error)
{
    return doGetFileSetting(pimpl->app->fileSettings(),key,value,error);
}

int MobileApp::getFileSettingDouble(const std::string key, double& value, Error& error)
{
    return doGetFileSetting(pimpl->app->fileSettings(),key,value,error);
}

int MobileApp::setFileSettingString(const std::string key, const std::string& value, Error& error)
{
    return doSetFileSetting(pimpl->app->fileSettings(),key,value,error);
}

int MobileApp::setFileSettingInt(const std::string key, int64_t value, Error& error)
{
    return doSetFileSetting(pimpl->app->fileSettings(),key,value,error);
}

int MobileApp::setFileSettingUInt(const std::string key, uint64_t value, Error& error)
{
    return doSetFileSetting(pimpl->app->fileSettings(),key,value,error);
}

int MobileApp::setFileSettingBool(const std::string key, bool value, Error& error)
{
    return doSetFileSetting(pimpl->app->fileSettings(),key,value,error);
}

int MobileApp::setFileSettingDouble(const std::string key, double value, Error& error)
{
    return doSetFileSetting(pimpl->app->fileSettings(),key,value,error);
}

//-----------------------------------------------------------------------------

const LockingBridge* MobileApp::locking() const
{
    return &pimpl->lockingBridge;
}

//-----------------------------------------------------------------------------

LockingBridge* MobileApp::locking()
{
    return &pimpl->lockingBridge;
}

//-----------------------------------------------------------------------------

std::string MobileApp::generateOid()
{
    auto oid=dataunit::ObjectId::generateId();
    return oid.toString();
}

//-----------------------------------------------------------------------------

std::string MobileApp::dateTimeToOid(const std::string& datetime)
{
    auto dt=common::DateTime::parseIsoString(datetime);
    if (dt)
    {
        return std::string{};
    }
    dataunit::ObjectId oid;
    oid.setDateTime(dt.value());
    return oid.toString();
}

//-----------------------------------------------------------------------------

std::string MobileApp::dateTimeToOid(uint64_t datetimeMs)
{
    auto dt=common::DateTime::fromEpochMs(datetimeMs);
    dataunit::ObjectId oid;
    oid.setDateTime(dt);
    return oid.toString();
}

//-----------------------------------------------------------------------------

std::string MobileApp::oidToDateTime(const std::string& oidStr)
{
    auto oid=dataunit::ObjectId::fromString(oidStr);
    if (oid)
    {
        return std::string{};
    }
    auto dt=common::DateTime::fromEpochMs(oid->timepoint());
    return dt.toIsoString();
}

//-----------------------------------------------------------------------------

uint64_t MobileApp::oidToEpochMs(const std::string& oidStr)
{
    auto oid=dataunit::ObjectId::fromString(oidStr);
    if (oid)
    {
        return 0;
    }
    return oid->timepoint();
}

//-----------------------------------------------------------------------------

HATN_CLIENTAPP_NAMESPACE::ClientApp* MobileApp::app() const
{
    return pimpl->app.get();
}

//-----------------------------------------------------------------------------

/******************************** LockingBridge *******************************/

LockingBridge::LockingBridge(ClientApp* app) : app(app)
{
}

//-----------------------------------------------------------------------------

void LockingBridge::lock()
{
    app->lockingController()->lock();
}

//-----------------------------------------------------------------------------

void LockingBridge::unlock()
{
    app->lockingController()->unlock();
}

//-----------------------------------------------------------------------------

void LockingBridge::updateLastActivity()
{
    app->lockingController()->updateLastActivity();
}

//-----------------------------------------------------------------------------

void LockingBridge::setBackground()
{
    app->lockingController()->setBackground();
}

//-----------------------------------------------------------------------------

void LockingBridge::setForeground()
{
    app->lockingController()->setForeground();
}

//-----------------------------------------------------------------------------

bool LockingBridge::isLocked() const
{
    return app->lockingController()->isLocked();
}

//-----------------------------------------------------------------------------

int LockingBridge::autoLockPeriod() const
{
    return static_cast<int>(app->lockingController()->autoLockPeriod());
}

//-----------------------------------------------------------------------------

int LockingBridge::autoLockMode() const
{
    return static_cast<int>(app->lockingController()->autoLockMode());
}

//-----------------------------------------------------------------------------

int LockingBridge::passphraseThrottlePeriod() const
{
    return static_cast<int>(app->lockingController()->passphraseThrottlePeriod());
}

//-----------------------------------------------------------------------------

int LockingBridge::passphraseThrottleDelay() const
{
    return static_cast<int>(app->lockingController()->passphraseThrottleDelay());
}

//-----------------------------------------------------------------------------
HATN_CLIENTAPP_MOBILE_NAMESPACE_END
