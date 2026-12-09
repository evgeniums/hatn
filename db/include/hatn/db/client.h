/*
    Copyright (c) 2020 - current, Evgeny Sidorov (decfile.com), All rights reserved.

    Distributed under the Boost Software License, Version 1.0. (See accompanying
    file LICENSE or copy at http://www.boost.org/LICENSE_1_0.txt)

*/

/****************************************************************************/

/** @file db/client.h
  *
  * Contains declaration of base database client.
  *
  */

/****************************************************************************/

#ifndef HATNDBCLIENT_H
#define HATNDBCLIENT_H

#include <vector>
#include <set>

#include <hatn/common/error.h>
#include <hatn/common/runonscopeexit.h>
#include <hatn/common/objectid.h>

#include <hatn/logcontext/context.h>
#include <hatn/logcontext/contextlogger.h>

#include <hatn/base/configtree.h>
#include <hatn/base/configobject.h>

#include <hatn/db/db.h>
#include <hatn/db/dberror.h>
#include <hatn/db/model.h>
#include <hatn/db/schema.h>
#include <hatn/db/topic.h>
#include <hatn/db/indexquery.h>
#include <hatn/db/update.h>
#include <hatn/db/find.h>
#include <hatn/db/transaction.h>
#include <hatn/db/encryptionmanager.h>

HATN_DB_NAMESPACE_BEGIN

class ClientEnvironment
{
    public:

        ClientEnvironment()=default;
        virtual ~ClientEnvironment()=default;

        ClientEnvironment(const ClientEnvironment&)=delete;
        ClientEnvironment(ClientEnvironment&&)=default;
        ClientEnvironment& operator=(const ClientEnvironment&)=delete;
        ClientEnvironment& operator=(ClientEnvironment&&)=default;
};

struct ClientConfig
{
    std::shared_ptr<base::ConfigTree> main;
    std::shared_ptr<base::ConfigTree> opt;

    base::ConfigTreePath mainPath;
    base::ConfigTreePath optPath;

    std::shared_ptr<EncryptionManager> encryptionManager;
    std::shared_ptr<ClientEnvironment> environment;

    std::string dbPath;
    std::string dbPrefix;

    bool enableBlob=true;

    ClientConfig(
            std::shared_ptr<base::ConfigTree> main,
            std::shared_ptr<base::ConfigTree> opt,
            base::ConfigTreePath mainPath,
            base::ConfigTreePath optPath,
            std::shared_ptr<EncryptionManager> encryptionManager=std::shared_ptr<EncryptionManager>{},
            std::shared_ptr<ClientEnvironment> environment=std::shared_ptr<ClientEnvironment>{}
        ) : main(std::move(main)),
            opt(std::move(opt)),
            mainPath(std::move(mainPath)),
            optPath(std::move(optPath)),
            encryptionManager(std::move(encryptionManager)),
            environment(std::move(environment))
    {}
};

class HATN_DB_EXPORT Client : public common::WithID
{
    public:

        Client(const lib::string_view& id=lib::string_view{});
        virtual ~Client();

        Client(const Client&)=delete;
        Client(Client&&)=default;
        Client& operator=(const Client&)=delete;
        Client& operator=(Client&&)=default;

        std::shared_ptr<ClientEnvironment> cloneEnvironment()
        {
            return doCloneEnvironment();
        }

        bool isOpen() const noexcept
        {            
            return m_open;
        }

        Error openDb(const ClientConfig& config, base::config_object::LogRecords& records, bool creatIfNotExists=true)
        {
            HATN_CTX_SCOPE("db::opendb")

            if (m_open)
            {
                HATN_CTX_SCOPE_LOCK()
                // DB_ALREADY_OPEN is a routine, idempotent-open condition, not the kind of
                // rare/fatal error that warrants freezing the scope stack for forensic
                // inspection. Without this unlock, a long-lived context that calls openDb()
                // more than once (e.g. one context reused across several openAdditionalDatabase
                // calls) accumulates one un-popped scope-stack entry per call forever
                // (leaveScope() skips pop_back() while locked). Mirrors the existing
                // HATN_CTX_SCOPE_ERROR+HATN_CTX_SCOPE_UNLOCK pattern used for the same reason
                // in api/ipp/client.ipp and contactlist/syncchat.cpp.
                HATN_CTX_SCOPE_UNLOCK()
                return dbError(DbError::DB_ALREADY_OPEN);
            }

            Error ec;
            auto onExit=[this,&ec](){
                if (!ec)
                {
                    m_open=true;
                }
            };
            auto scopeGuard=HATN_COMMON_NAMESPACE::makeScopeGuard(std::move(onExit));\
            std::ignore=scopeGuard;
            doOpenDb(config,ec,records,creatIfNotExists);
            HATN_CHECK_EC(ec)
            return OK;
        }

        /**
         * @brief closeDb
         * @return
         *
         * @note Not thread safe! Before closing db make sure that all other threads with db access are not running.
         */
        Error closeDb()
        {
            HATN_CTX_SCOPE("db::closedb")
            if (m_open)
            {
                Error ec;
                HATN_SCOPE_GUARD([this](){m_open=false;})
                doCloseDb(ec);
                return ec;
            }
            return OK;
        }

        /**
         * @brief Pause backend background work (e.g. compaction) without closing the database.
         *
         * Mobile background-lifecycle hook: lets the app quiesce the database (so it holds no
         * in-progress background writes/locks) while staying open, cheaper and faster to reverse
         * than a full closeDb()/openDb() cycle. Backends that have no such concept (default here)
         * simply no-op.
         */
        Error pauseBackgroundWork()
        {
            HATN_CTX_SCOPE("db::pausebackgroundwork")
            if (m_open)
            {
                return doPauseBackgroundWork();
            }
            HATN_CTX_SCOPE_LOCK()
            return dbError(DbError::DB_NOT_OPEN);
        }

        /**
         * @brief Resume backend background work paused by pauseBackgroundWork().
         */
        Error resumeBackgroundWork()
        {
            HATN_CTX_SCOPE("db::resumebackgroundwork")
            if (m_open)
            {
                return doResumeBackgroundWork();
            }
            HATN_CTX_SCOPE_LOCK()
            return dbError(DbError::DB_NOT_OPEN);
        }

        /**
         * @brief Flush any in-memory writes (e.g. WAL/memtables) to durable storage without closing.
         * @param sync Wait for the flush to complete before returning.
         */
        Error flush(bool sync=true)
        {
            HATN_CTX_SCOPE("db::flush")
            if (m_open)
            {
                return doFlush(sync);
            }
            HATN_CTX_SCOPE_LOCK()
            return dbError(DbError::DB_NOT_OPEN);
        }

        Error createDb(const ClientConfig& config, base::config_object::LogRecords& records)
        {
            HATN_CTX_SCOPE("db::createdb")
            return doCreateDb(config,records);
        }

        Error destroyDb(const ClientConfig& config, base::config_object::LogRecords& records)
        {
            HATN_CTX_SCOPE("db::destroydb")
            return doDestroyDb(config,records);
        }

        Error setSchema(std::shared_ptr<Schema> schema)
        {
            HATN_CTX_SCOPE("db::setschema")
            if (m_open)
            {
                return doSetSchema(std::move(schema));
            }
            HATN_CTX_SCOPE_LOCK()
            return dbError(DbError::DB_NOT_OPEN);
        }

        Result<std::shared_ptr<Schema>> schema() const
        {
            HATN_CTX_SCOPE("db::schema")
            if (m_open)
            {
                return doGetSchema();
            }
            HATN_CTX_SCOPE_LOCK()
            return dbError(DbError::DB_NOT_OPEN);
        }

        Error checkSchema()
        {
            HATN_CTX_SCOPE("db::checkschema")
            if (m_open)
            {
                return doCheckSchema();
            }
            HATN_CTX_SCOPE_LOCK()
            return dbError(DbError::DB_NOT_OPEN);
        }

        Error migrateSchema()
        {
            HATN_CTX_SCOPE("db::migrateschema")
            if (m_open)
            {
                return doMigrateSchema();
            }
            HATN_CTX_SCOPE_LOCK()
            return dbError(DbError::DB_NOT_OPEN);
        }

        Error addDatePartitions(const std::vector<ModelInfo>& models, const common::Date& to,
                                const common::Date& from=common::Date::currentUtc())
        {
            HATN_CTX_SCOPE("db::adddatepartitions")
            if (m_open)
            {
                return doAddDatePartitions(models,datePartitionRanges(models,to,from));
            }
            HATN_CTX_SCOPE_LOCK()
            return dbError(DbError::DB_NOT_OPEN);
        }

        Result<std::set<common::DateRange>> listDatePartitions()
        {
            HATN_CTX_SCOPE("db::listdatepartitions")
            return doListDatePartitions();
        }

        /**
         * @brief deleteDatePartitions
         * @param models
         * @param to
         * @param from
         * @return
         *
         * @note Not thread safe! Before deleting partitions make sure that all other threads with db access are not running.
         */
        Error deleteDatePartitions(const std::vector<ModelInfo>& models, const common::Date& to,
                                   const common::Date& from)
        {
            HATN_CTX_SCOPE("db::deletedatepartitions")
            if (m_open)
            {
                return doDeleteDatePartitions(models,datePartitionRanges(models,to,from));
            }
            HATN_CTX_SCOPE_LOCK()
            return dbError(DbError::DB_NOT_OPEN);
        }

        static std::set<common::DateRange> datePartitionRanges(const std::vector<ModelInfo>& models, const common::Date& to, const common::Date& from=common::Date{});

        /**
         * @brief deleteTopic
         * @param topic
         * @return
         *
         * @note Currently not thread safe per topic. Make sure that other threads do not have access to the topic.
         */
        Error deleteTopic(Topic topic)
        {
            HATN_CTX_SCOPE("db::deletetopic")
            if (m_open)
            {
                return doDeleteTopic(topic);
            }

            HATN_CTX_SCOPE_LOCK()
            return dbError(DbError::DB_NOT_OPEN);
        }

        /**
         * @brief isTopicEmpty
         * @param topic
         * @return
         *
         * @note Currently not thread safe per topic. Make sure that other threads do not have access to the topic.
         */
        Error isTopicEmpty(Topic /*topic*/)
        {
            //! @todo Implement checking if topic is empty.
            HATN_CTX_SCOPE("db::istopicempty")
            HATN_CTX_SCOPE_LOCK()
            return commonError(CommonError::NOT_IMPLEMENTED);
        }

        template <typename ModelT>
        Error create(Topic topic,
                     const std::shared_ptr<ModelT>& model,
                     const dataunit::Unit* object,
                     Transaction* tx=nullptr
                     )
        {
            HATN_CTX_SCOPE("db::create")
            if (m_open)
            {
                return doCreate(topic,*model->info,object,tx);
            }
            HATN_CTX_SCOPE_LOCK()
            return dbError(DbError::DB_NOT_OPEN);
        }

        template <typename ModelT>
        Result<DbObjectT<typename ModelT::ManagedType>> read(Topic topic,
                                                const std::shared_ptr<ModelT>& model,
                                                const ObjectId& id,
                                                Transaction* tx=nullptr,
                                                bool forUpdate=false,
                                                const TimePointFilter& tpFilter=TimePointFilter{})
        {
            checkPartitionField(model);

            HATN_CTX_SCOPE("db::read")
            if (m_open)
            {
                return afterRead(model,doRead(topic,*model->info,id,tx,forUpdate),tpFilter);
            }

            HATN_CTX_SCOPE_LOCK()
            return dbError(DbError::DB_NOT_OPEN);
        }

        template <typename ModelT>
        Result<DbObjectT<typename ModelT::ManagedType>> read(Topic topic,
                                                const std::shared_ptr<ModelT>& model,
                                                const ObjectId& id,
                                                const common::Date& date,
                                                Transaction* tx=nullptr,
                                                bool forUpdate=false,
                                                const TimePointFilter& tpFilter=TimePointFilter{})
        {
            HATN_CTX_SCOPE("db::readupdate")
            if (m_open)
            {
                return afterRead(model,doRead(topic,*model->info,id,date,tx,forUpdate),tpFilter);
            }

            HATN_CTX_SCOPE_LOCK()
            return dbError(DbError::DB_NOT_OPEN);
        }

        template <typename ModelT>
        Error update(Topic topic,
                       const std::shared_ptr<ModelT>& model,
                       const ObjectId& id,
                       const update::Request& request,                       
                       const common::Date& date,
                       Transaction* tx=nullptr)
        {
            HATN_CTX_SCOPE("db::update")
            if (m_open)
            {
                return doUpdateObject(topic,*model->info,id,request,date,tx);
            }

            HATN_CTX_SCOPE_LOCK()
            return dbError(DbError::DB_NOT_OPEN);
        }

        template <typename ModelT>
        Error update(Topic topic,
                     const std::shared_ptr<ModelT>& model,
                     const ObjectId& id,
                     const update::Request& request,
                     Transaction* tx=nullptr)
        {
            checkPartitionField(model);

            HATN_CTX_SCOPE("db::update")
            if (m_open)
            {
                return doUpdateObject(topic,*model->info,id,request,tx);
            }

            HATN_CTX_SCOPE_LOCK()
            return dbError(DbError::DB_NOT_OPEN);
        }

        template <typename ModelT>
        Result<DbObjectT<typename ModelT::ManagedType>> readUpdate(Topic topic,
                           const std::shared_ptr<ModelT>& model,
                           const ObjectId& id,
                           const update::Request& request,                           
                           const common::Date& date,
                           update::ModifyReturn returnMode=update::ModifyReturn::After,
                           Transaction* tx=nullptr,
                           const TimePointFilter& tpFilter=TimePointFilter{}
                    )
        {
            HATN_CTX_SCOPE("db::readupdate")
            if (m_open)
            {
                return afterRead(model,doReadUpdate(topic,*model->info,id,request,date,returnMode,tx),tpFilter);
            }

            HATN_CTX_SCOPE_LOCK()
            return dbError(DbError::DB_NOT_OPEN);
        }

        template <typename ModelT>
        Result<DbObjectT<typename ModelT::ManagedType>> readUpdate(Topic topic,
                                                      const std::shared_ptr<ModelT>& model,
                                                      const ObjectId& id,
                                                      const update::Request& request,
                                                      update::ModifyReturn returnMode=update::ModifyReturn::After,
                                                      Transaction* tx=nullptr,
                                                      const TimePointFilter& tpFilter=TimePointFilter{}
                                                      )
        {
            checkPartitionField(model);

            HATN_CTX_SCOPE("db::readupdate")
            if (m_open)
            {
                return afterRead(model,doReadUpdate(topic,*model->info,id,request,returnMode,tx),tpFilter);
            }

            HATN_CTX_SCOPE_LOCK()
            return dbError(DbError::DB_NOT_OPEN);
        }


        template <typename ModelT>
        Error deleteObject(Topic topic,
                            const std::shared_ptr<ModelT>& model,
                            const ObjectId& id,
                            const common::Date& date,
                            Transaction* tx=nullptr)
        {
            HATN_CTX_SCOPE("db::delete")
            if (m_open)
            {
                return doDeleteObject(topic,*model->info,id,date,tx);
            }

            HATN_CTX_SCOPE_LOCK()
            return dbError(DbError::DB_NOT_OPEN);
        }

        template <typename ModelT>
        Error deleteObject(Topic topic,
                            const std::shared_ptr<ModelT>& model,
                            const ObjectId& id,
                            Transaction* tx=nullptr)
        {
            checkPartitionField(model);

            HATN_CTX_SCOPE("db::delete")
            if (m_open)
            {
                return doDeleteObject(topic,*model->info,id,tx);
            }

            HATN_CTX_SCOPE_LOCK()
            return dbError(DbError::DB_NOT_OPEN);
        }

        template <typename ModelT, typename IndexT>
        Result<HATN_COMMON_NAMESPACE::pmr::vector<DbObject>> find(
            const std::shared_ptr<ModelT>& model,
            const Query<IndexT>& query
        )
        {
            HATN_CTX_SCOPE("db::find")
            if (m_open)
            {
                ModelIndexQuery q{query,model->model.indexId(query.indexT())};

                return doFind(*model->info,q);
            }

            HATN_CTX_SCOPE_LOCK()
            return dbError(DbError::DB_NOT_OPEN);
        }

        template <typename ModelT>
        Result<HATN_COMMON_NAMESPACE::pmr::vector<DbObject>> find(
                const std::shared_ptr<ModelT>& model,
                const ModelIndexQuery& query
            )
        {
            HATN_CTX_SCOPE("db::find")
            if (m_open)
            {
                return doFind(*model->info,query);
            }

            HATN_CTX_SCOPE_LOCK()
            return dbError(DbError::DB_NOT_OPEN);
        }

        /**
         * @brief Finds every object of a model in a topic.
         * @param topic Topic.
         * @param model Model.
         * @param order Order by object ID.
         * @return Every object of the topic, in one vector.
         *
         * The query has no limit (find() and count() stop at IndexQuery::DefaultLimit, 100 rows,
         * when a query has no limit of its own; findAll() does not). Meant for tables that are bounded by design.
         * A table that grows without bound is better read in batches: find() over oidIdx() with setLimit(),
         * continuing from the last object ID.
         */
        template <typename ModelT>
        Result<HATN_COMMON_NAMESPACE::pmr::vector<DbObject>> findAll(
                Topic topic,
                const std::shared_ptr<ModelT>& model,
                query::Order order=query::Asc
            )
        {
            HATN_CTX_SCOPE("db::findall")
            if (m_open)
            {
                auto query=makeQuery(oidIdx(),query::where(object::_id,query::gte,query::First,order),topic);
                query.setLimit(0);
                ModelIndexQuery q{query,model->model.indexId(query.indexT())};

                return doFind(*model->info,q);
            }

            HATN_CTX_SCOPE_LOCK()
            return dbError(DbError::DB_NOT_OPEN);
        }

        /**
         * @brief Finds every object of a date-partitioned model in a topic, in every partition.
         *
         * No limit, as findAll().
         */
        template <typename ModelT>
        Result<HATN_COMMON_NAMESPACE::pmr::vector<DbObject>> findAllPartitioned(
            Topic topic,
            const std::shared_ptr<ModelT>& model,
            query::Order order=query::Asc
            )
        {
            HATN_CTX_SCOPE("db::findall")
            if (m_open)
            {
                auto query=makeQuery(oidIdx(),query::where_partitioned(oidPartitionIdx(),object::_id,query::gte,query::First,order),topic);
                query.setLimit(0);
                ModelIndexQuery q{query,model->model.indexId(query.indexT())};

                return doFind(*model->info,q);
            }

            HATN_CTX_SCOPE_LOCK()
            return dbError(DbError::DB_NOT_OPEN);
        }

        /**
         * @brief findCb
         * @param model
         * @param query
         * @param cb
         * @param tx
         * @param forUpdate
         * @return
         *
         * @note For partitioned models the order of objects matches query's order only when
         * the query defines the same sorting for both objects and partitions. Otherwise,
         * in partitioned models order is maintained only within a scope of each partition.
         */
        template <typename ModelT, typename IndexT>
        Error findCb(
                const std::shared_ptr<ModelT>& model,
                const Query<IndexT>& query,
                const FindCb& cb,
                Transaction* tx=nullptr,
                bool forUpdate=false
            )
        {
            HATN_CTX_SCOPE("db::findcb")
            if (m_open)
            {
                ModelIndexQuery q{query,model->model.indexId(query.indexT())};

                return doFindCb(*model->info,q,cb,tx,forUpdate);
            }

            HATN_CTX_SCOPE_LOCK()
            return dbError(DbError::DB_NOT_OPEN);
        }

        template <typename ModelT, typename IndexT>
        Result<DbObjectT<typename ModelT::ManagedType>> findOne(
            const std::shared_ptr<ModelT>& model,
            const Query<IndexT>& query
            )
        {
            HATN_CTX_SCOPE("db::findone")
            if (m_open)
            {
                ModelIndexQuery q{query,model->model.indexId(query.indexT())};
                auto r=doFindOne(*model->info,q);
                HATN_CHECK_RESULT(r)
                return DbObjectT<typename ModelT::ManagedType>{r.takeValue()};
            }

            HATN_CTX_SCOPE_LOCK()
            return dbError(DbError::DB_NOT_OPEN);
        }

        template <typename ModelT, typename IndexT>
        Result<DbObjectT<typename ModelT::ManagedType>> findOneForUpdate(
                const std::shared_ptr<ModelT>& model,
                const Query<IndexT>& query,
                Transaction* tx=nullptr
            )
        {
            HATN_CTX_SCOPE("db::findone")
            if (m_open)
            {
                ModelIndexQuery q{query,model->model.indexId(query.indexT())};
                auto r=doFindOneForUpdate(*model->info,q,tx);
                HATN_CHECK_RESULT(r)
                return DbObjectT<typename ModelT::ManagedType>{r.takeValue()};
            }

            HATN_CTX_SCOPE_LOCK()
            return dbError(DbError::DB_NOT_OPEN);
        }

        template <typename ModelT, typename QueryT>
        Result<size_t> count(
            const std::shared_ptr<ModelT>& model,
            const QueryT& query
            )
        {
            HATN_CTX_SCOPE("db::count")
            if (m_open)
            {
                ModelIndexQuery q{query,model->model.indexId(query.indexT())};
                return doCount(*model->info,q);
            }

            HATN_CTX_SCOPE_LOCK()
            return dbError(DbError::DB_NOT_OPEN);
        }

        /**
         * @brief count
         * @param model
         * @param topic
         * @return
         *
         * @note For rocksdb driver not valid for models with TTL.
         */
        template <typename ModelT>
        Result<size_t> count(
            const std::shared_ptr<ModelT>& model
            )
        {
            HATN_CTX_SCOPE("db::countmodel")
            if (m_open)
            {
                return doCount(*model->info,Topic{});
            }

            HATN_CTX_SCOPE_LOCK()
            return dbError(DbError::DB_NOT_OPEN);
        }

        /**
         * @brief count
         * @param model
         * @param topic
         * @return
         *
         * @note For rocksdb driver not valid for models with TTL.
         */
        template <typename ModelT>
        Result<size_t> count(
            const std::shared_ptr<ModelT>& model,
            Topic topic
            )
        {
            HATN_CTX_SCOPE("db::countmodel")
            if (m_open)
            {
                return doCount(*model->info,topic);
            }

            HATN_CTX_SCOPE_LOCK()
            return dbError(DbError::DB_NOT_OPEN);
        }

        /**
         * @brief count
         * @param model
         * @param topic
         * @return
         *
         * @note For rocksdb driver not valid for models with TTL.
         */
        template <typename ModelT>
        Result<size_t> count(
            const std::shared_ptr<ModelT>& model,
            const common::Date& date,
            Topic topic=Topic{}
            )
        {
            HATN_CTX_SCOPE("db::countmodel")
            if (m_open)
            {
                return doCount(*model->info,date,topic);
            }

            HATN_CTX_SCOPE_LOCK()
            return dbError(DbError::DB_NOT_OPEN);
        }

        template <typename ModelT, typename QueryT>
        Result<size_t> deleteMany(
                const std::shared_ptr<ModelT>& model,
                const QueryT& query,
                Transaction* tx=nullptr
            )
        {
            HATN_CTX_SCOPE("db::deletemany")
            if (m_open)
            {
                ModelIndexQuery q{query,model->model.indexId(query.indexT())};
                return doDeleteMany(*model->info,q,tx);
            }

            HATN_CTX_SCOPE_LOCK()
            return dbError(DbError::DB_NOT_OPEN);
        }

        template <typename ModelT, typename QueryT>
        Result<size_t> deleteManyBulk(
            const std::shared_ptr<ModelT>& model,
            const QueryT& query,
            Transaction* tx=nullptr
            )
        {
            HATN_CTX_SCOPE("db::deletemanyb")
            if (m_open)
            {
                ModelIndexQuery q{query,model->model.indexId(query.indexT())};
                return doDeleteManyBulk(*model->info,q,tx);
            }

            HATN_CTX_SCOPE_LOCK()
            return dbError(DbError::DB_NOT_OPEN);
        }

        template <typename ModelT, typename QueryT>
        Result<size_t> updateMany(
                const std::shared_ptr<ModelT>& model,
                const QueryT& query,
                const update::Request& request,
                Transaction* tx=nullptr
            )
        {
            HATN_CTX_SCOPE("db::updatemany")
            if (m_open)
            {
                ModelIndexQuery q{query,model->model.indexId(query.indexT())};
                return doUpdateMany(*model->info,q,request,tx);
            }

            HATN_CTX_SCOPE_LOCK()
            return dbError(DbError::DB_NOT_OPEN);
        }

        template <typename ModelT, typename QueryT>
        Result<DbObjectT<typename ModelT::ManagedType>> findUpdateCreate(
                                                      const std::shared_ptr<ModelT>& model,
                                                      const QueryT& query,
                                                      const update::Request& request,
                                                      const HATN_COMMON_NAMESPACE::SharedPtr<dataunit::Unit>& object,
                                                      update::ModifyReturn returnMode=update::ModifyReturn::After,
                                                      Transaction* tx=nullptr)
        {
            HATN_CTX_SCOPE("db::findupdatecreate")
            if (m_open)
            {
                ModelIndexQuery q{query,model->model.indexId(query.indexT())};
                return afterRead(model,doFindUpdateCreate(*model->info,q,request,object,returnMode,tx),TimePointFilter{});
            }

            HATN_CTX_SCOPE_LOCK()
            return dbError(DbError::DB_NOT_OPEN);
        }

        template <typename ModelT, typename QueryT>
        Result<DbObjectT<typename ModelT::ManagedType>> findUpdate(
            const std::shared_ptr<ModelT>& model,
            const QueryT& query,
            const update::Request& request,
            update::ModifyReturn returnMode=update::ModifyReturn::After,
            Transaction* tx=nullptr)
        {
            HATN_CTX_SCOPE("db::findupdate")
            if (m_open)
            {
                ModelIndexQuery q{query,model->model.indexId(query.indexT())};
                return afterRead(model,doFindUpdateCreate(*model->info,q,request,
                                                           HATN_COMMON_NAMESPACE::SharedPtr<dataunit::Unit>{},
                                                           returnMode,tx),TimePointFilter{});
            }

            HATN_CTX_SCOPE_LOCK()
            return dbError(DbError::DB_NOT_OPEN);
        }

        //! @todo Test list model topics

        template <typename ModelT>
        Result<std::pmr::set<Topic>>
        listModelTopics(
            const std::shared_ptr<ModelT>& model,
            const common::Date& partitionDate,
            bool onlyDefaultPartition=true
            )
        {
            auto range=datePartition(partitionDate,model->model);
            return listModelTopics(*model->info,range,onlyDefaultPartition);
        }

        template <typename ModelT>
        Result<std::pmr::set<Topic>>
        listModelTopics(
            const std::shared_ptr<ModelT>& model,
            const common::DateRange& partitionDateRange={},
            bool onlyDefaultPartition=true
            )
        {
            HATN_CTX_SCOPE("listmodeltopics")
            if (m_open)
            {
                return doListModelTopics(*model->info,partitionDateRange,onlyDefaultPartition);
            }

            HATN_CTX_SCOPE_LOCK()
            return dbError(DbError::DB_NOT_OPEN);
        }

        /**
         * @brief Put back the topics of a model that have objects but are missing from the registry of topics of the model.
         *
         * A query without a topic looks in the topics of the registry only, so a topic that is lost from it hides its objects from
         * such a query. The registry is derived from the objects and is rebuilt from them. A lookup without a topic that finds nothing
         * does it by itself (at most once in ten minutes for a model), so a caller needs this only to repair a database at a moment
         * of its own choice. A driver that has no such registry puts back nothing.
         *
         * @return Number of topics that were put back.
         */
        template <typename ModelT>
        Result<size_t> reconcileModelTopics(const std::shared_ptr<ModelT>& model)
        {
            HATN_CTX_SCOPE("reconcilemodeltopics")
            if (m_open)
            {
                return doReconcileModelTopics(*model->info);
            }

            HATN_CTX_SCOPE_LOCK()
            return dbError(DbError::DB_NOT_OPEN);
        }

        /**
         * @brief Delete the registry entry of a topic of a model, the objects of the topic stay.
         *
         * Makes the state that reconcileModelTopics() repairs. For tests of that repair, not for application code.
         */
        template <typename ModelT>
        Error deleteModelTopicRegistration(const std::shared_ptr<ModelT>& model, Topic topic)
        {
            HATN_CTX_SCOPE("deletemodeltopicregistration")
            if (m_open)
            {
                return doDeleteModelTopicRegistration(*model->info,topic);
            }

            HATN_CTX_SCOPE_LOCK()
            return dbError(DbError::DB_NOT_OPEN);
        }

        Error transaction(const TransactionFn& fn)
        {
            HATN_CTX_SCOPE("db::transaction")

            // Must be gated like every other operation: after closeDb() the backend handler is
            // gone, so a late transaction (e.g. one still queued when the app closes) would
            // dereference a null handler instead of failing with DB_NOT_OPEN.
            if (m_open)
            {
                return doTransaction(fn);
            }

            HATN_CTX_SCOPE_LOCK()
            return dbError(DbError::DB_NOT_OPEN);
        }

    protected:

        virtual Error doCreateDb(const ClientConfig& config, base::config_object::LogRecords& records)=0;
        virtual Error doDestroyDb(const ClientConfig& config, base::config_object::LogRecords& records)=0;

        virtual void doOpenDb(const ClientConfig& config, Error& ec, base::config_object::LogRecords& records, bool creatIfNotExists)=0;
        virtual void doCloseDb(Error& ec)=0;

        // Default no-ops (not pure virtual) so backends without a background-work/flush concept
        // don't need to implement them — mirrors the doCloneEnvironment() precedent below.
        virtual Error doPauseBackgroundWork()
        {
            return OK;
        }

        virtual Error doResumeBackgroundWork()
        {
            return OK;
        }

        virtual Error doFlush(bool /*sync*/)
        {
            return OK;
        }

        virtual Error doSetSchema(std::shared_ptr<Schema> schema)=0;
        virtual Result<std::shared_ptr<Schema>> doGetSchema() const=0;
        virtual Error doCheckSchema()=0;
        virtual Error doMigrateSchema()=0;

        virtual Error doAddDatePartitions(const std::vector<ModelInfo>& models, const std::set<common::DateRange>& dateRanges)=0;
        virtual Error doDeleteDatePartitions(const std::vector<ModelInfo>& models, const std::set<common::DateRange>& dateRanges)=0;
        virtual Result<std::set<common::DateRange>> doListDatePartitions()=0;

        virtual Error doDeleteTopic(Topic topic)=0;

        virtual Error doCreate(Topic topic, const ModelInfo& model, const dataunit::Unit* object, Transaction* tx)=0;

        virtual Result<DbObject> doRead(Topic topic,
                                                                 const ModelInfo& model,
                                                                 const ObjectId& id,
                                                                 Transaction* tx,
                                                                 bool forUpdate
        )=0;
        virtual Result<DbObject> doRead(Topic topic,
                                                                 const ModelInfo& model,
                                                                 const ObjectId& id,
                                                                 const common::Date& date,
                                                                 Transaction* tx,
                                                                 bool forUpdate
                                                                 )=0;

        virtual Error doDeleteObject(Topic topic,
                           const ModelInfo& model,
                           const ObjectId& id,
                           const common::Date& date,
                           Transaction* tx)=0;

        virtual Error doDeleteObject(Topic topic,
                                     const ModelInfo& model,
                                     const ObjectId& id,
                                     Transaction* tx)=0;

        virtual Error doUpdateObject(Topic topic,
                             const ModelInfo& model,
                             const ObjectId& id,
                             const update::Request& request,
                             const common::Date& date,
                             Transaction* tx)=0;

        virtual Error doUpdateObject(Topic topic,
                               const ModelInfo& model,
                               const ObjectId& id,
                               const update::Request& request,                               
                               Transaction* tx)=0;

        virtual Result<DbObject> doReadUpdate(Topic topic,
                                     const ModelInfo& model,
                                     const ObjectId& id,
                                     const update::Request& request,                                     
                                     const common::Date& date,
                                     update::ModifyReturn returnMode,
                                     Transaction* tx)=0;

        virtual Result<DbObject> doReadUpdate(Topic topic,
                                                                       const ModelInfo& model,
                                                                       const ObjectId& id,
                                                                       const update::Request& request,                                                                       
                                                                       update::ModifyReturn returnMode,
                                                                       Transaction* tx)=0;

        virtual Result<HATN_COMMON_NAMESPACE::pmr::vector<DbObject>> doFind(
            const ModelInfo& model,
            const ModelIndexQuery& query
        ) =0;

        virtual Error doFindCb(
            const ModelInfo& model,
            const ModelIndexQuery& query,
            const FindCb& cb,
            Transaction* tx,
            bool forUpdate
        ) =0;

        virtual Result<DbObject> doFindOne(
            const ModelInfo& model,
            const ModelIndexQuery& query
        )=0;

        virtual Result<DbObject> doFindOneForUpdate(
            const ModelInfo& model,
            const ModelIndexQuery& query,
            Transaction* tx
        )=0;

        virtual Result<size_t> doCount(
            const ModelInfo& model,
            const ModelIndexQuery& query
        ) =0;

        virtual Result<size_t> doCount(
            const ModelInfo& model,
            Topic topic
        ) =0;

        virtual Result<size_t> doCount(
            const ModelInfo& model,
            const common::Date& date,
            Topic topic
        ) =0;

        virtual Result<size_t> doUpdateMany(
            const ModelInfo& model,
            const ModelIndexQuery& query,
            const update::Request& request,
            Transaction* tx
        ) =0;

        virtual Result<DbObject> doFindUpdateCreate(
                                            const ModelInfo& model,
                                            const ModelIndexQuery& query,
                                            const update::Request& request,
                                            const HATN_COMMON_NAMESPACE::SharedPtr<dataunit::Unit>& object,
                                            update::ModifyReturn returnMode,
                                            Transaction* tx)=0;

        virtual Result<size_t> doDeleteMany(
            const ModelInfo& model,
            const ModelIndexQuery& query,
            Transaction* tx
        ) =0;

        virtual Result<size_t> doDeleteManyBulk(
            const ModelInfo& model,
            const ModelIndexQuery& query,
            Transaction* tx
        ) =0;

        virtual Error doTransaction(const TransactionFn& fn)=0;

        virtual std::shared_ptr<ClientEnvironment> doCloneEnvironment()
        {
            return std::shared_ptr<ClientEnvironment>{};
        }

        virtual Result<std::pmr::set<Topic>>
        doListModelTopics(
            const ModelInfo& model,
            const common::DateRange& partitionDateRange,
            bool onlyDefaultPartition
        )=0;

        virtual Result<size_t> doReconcileModelTopics(const ModelInfo& /*model*/)
        {
            return size_t(0);
        }

        virtual Error doDeleteModelTopicRegistration(const ModelInfo& /*model*/, Topic /*topic*/)
        {
            return Error{};
        }

        void setClosed() noexcept
        {
            m_open=false;
        }

    private:

        template <typename T>
        static Error checkTpFilter(
                const T& obj,
                const TimePointFilter& tpFilter
            )
        {
            if (tpFilter && !tpFilter.filterTimePoint(obj))
            {
                HATN_CTX_SCOPE_ERROR("filter-timepoint")
                return dbError(DbError::NOT_FOUND);
            }
            return OK;
        }

        template <typename ModelT>
        static Result<DbObjectT<typename ModelT::ManagedType>> afterRead(
                const std::shared_ptr<ModelT>&,
                Result<DbObject>&& r,
                const TimePointFilter& tpFilter
            )
        {
            if (r)
            {
                return r.takeError();
            }
            if (r.value().isNull())
            {
                return DbObjectT<typename ModelT::ManagedType>{};
            }
            auto res=DbObjectT<typename ModelT::ManagedType>{r.takeValue()};
            auto ec=checkTpFilter(res.value(),tpFilter);
            HATN_CHECK_EC(ec)
            return res;
        }

        template <typename ModelT>
        void checkPartitionField(const std::shared_ptr<ModelT>&)
        {
            using modelType=typename ModelT::ModelType;
            static_assert(
                !modelType::isDatePartitioned() || modelType::isDatePartitionObjectId(),
                "Date must be presented in arguments because partition field is not object::_id"
                );
        }

        bool m_open;
};

HATN_DB_NAMESPACE_END

#endif // HATNDBCLIENT_H_H
