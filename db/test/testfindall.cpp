/*
    Copyright (c) 2020 - current, Evgeny Sidorov (decfile.com), All rights reserved.

    Distributed under the Boost Software License, Version 1.0. (See accompanying
    file LICENSE or copy at http://www.boost.org/LICENSE_1_0.txt)

*/

/****************************************************************************/

/** @file db/test/testfindall.cpp
 *
 * Client::findAll() returns every object of a topic, past the default query limit (IndexQuery::DefaultLimit, 100).
 * It used to stop at the oldest 100 with no error and no flag. find() and count() keep the default limit for a
 * query without a limit of its own; the count case below documents that.
*/

/****************************************************************************/

#include <algorithm>
#include <vector>

#include <boost/test/unit_test.hpp>

#include <hatn/common/datetime.h>

#include <hatn/test/multithreadfixture.h>

#include <hatn/db/schema.h>

#include <hatn/dataunit/syntax.h>

#include <hatn/dataunit/ipp/syntax.ipp>
#include <hatn/dataunit/ipp/wirebuf.ipp>
#include <hatn/dataunit/ipp/objectid.ipp>

#include <hatn/db/object.h>
#include <hatn/db/model.h>

#include "hatn_test_config.h"
#include "initdbplugins.h"
#include "preparedb.h"

#ifdef HATN_ENABLE_PLUGIN_ROCKSDB
#include <hatn/db/plugins/rocksdb/ipp/fieldvaluetobuf.ipp>
#include <hatn/db/plugins/rocksdb/ipp/rocksdbmodels.ipp>
#endif

HATN_USING
HATN_DATAUNIT_USING
HATN_DB_USING
HATN_TEST_USING

namespace {

HDU_UNIT_WITH(fa1,(HDU_BASE(object)),
    HDU_FIELD(seq,TYPE_UINT32,1)
)

HATN_DB_INDEX(fa1_seq_idx,fa1::seq)

HATN_DB_MODEL(modelFa1,fa1,fa1_seq_idx())

#ifdef HATN_ENABLE_PLUGIN_ROCKSDB
namespace rdb=HATN_ROCKSDB_NAMESPACE;
#endif

void registerModels()
{
#ifdef HATN_ENABLE_PLUGIN_ROCKSDB
    rdb::RocksdbModels::instance().registerModel(modelFa1());
#endif
}

void init()
{
    ModelRegistry::free();
#ifdef HATN_ENABLE_PLUGIN_ROCKSDB
    rdb::RocksdbSchemas::free();
    rdb::RocksdbModels::free();
#endif
    registerModels();
}

template <typename ...Models>
auto initSchema(Models&& ...models)
{
    auto schema1=makeSchema("schema_findall",std::forward<Models>(models)...);

#ifdef HATN_ENABLE_PLUGIN_ROCKSDB
    rdb::RocksdbSchemas::instance().registerSchema(schema1);
#endif

    return schema1;
}

template <typename T>
void setSchemaToClient(std::shared_ptr<Client> client, const T& schema)
{
    auto ec=client->setSchema(schema);
    BOOST_REQUIRE(!ec);
    auto s=client->schema();
    BOOST_REQUIRE(!s);
    BOOST_CHECK_EQUAL(s->get()->name(),schema->name());
}

//! More than four times the default limit (450 is the count that found the cap in a client test).
constexpr size_t ObjectCount=450;
//! Objects of another topic, that findAll() of the first topic must not return.
constexpr size_t OtherTopicCount=30;

//! Creates `count` objects in `topic` and returns their object IDs in ascending order.
std::vector<ObjectId> fill(std::shared_ptr<Client> client, Topic topic, size_t count)
{
    std::vector<ObjectId> oids;
    oids.reserve(count);
    for (size_t i=0;i<count;i++)
    {
        auto o=makeInitObject<fa1::type>();
        o.setFieldValue(fa1::seq,static_cast<uint32_t>(i));
        auto ec=client->create(topic,modelFa1(),&o);
        BOOST_REQUIRE(!ec);
        oids.push_back(o.fieldValue(object::_id));
    }
    std::sort(oids.begin(),oids.end());
    return oids;
}

//! Checks that `found` holds exactly the objects `expected`, in that order.
template <typename FoundT>
void checkOids(const FoundT& found, const std::vector<ObjectId>& expected)
{
    BOOST_REQUIRE_EQUAL(found.size(),expected.size());
    for (size_t i=0;i<expected.size();i++)
    {
        const auto* unit=found.at(i).template unit<fa1::type>();
        BOOST_REQUIRE(unit!=nullptr);
        BOOST_CHECK_MESSAGE(unit->fieldValue(object::_id)==expected[i],"object at position "<<i<<" is not the expected one");
    }
}

} // anonymous namespace

BOOST_AUTO_TEST_SUITE(TestFindAll, *boost::unit_test::fixture<HATN_TEST_NAMESPACE::DbTestFixture>())

BOOST_AUTO_TEST_CASE(EveryObjectPastTheDefaultLimit)
{
    init();
    auto s1=initSchema(modelFa1());

    auto handler=[&s1](std::shared_ptr<DbPlugin>, std::shared_ptr<Client> client)
    {
        setSchemaToClient(client,s1);
        BOOST_REQUIRE_EQUAL(IndexQuery::defaultLimit(),100u);

        Topic topic1{"topic1"};
        Topic topic2{"topic2"};
        auto oids1=fill(client,topic1,ObjectCount);
        auto oids2=fill(client,topic2,OtherTopicCount);

        // ascending: every object, oldest first
        auto r1=client->findAll(topic1,modelFa1());
        BOOST_REQUIRE(!r1);
        checkOids(r1.value(),oids1);

        // descending: every object, newest first
        auto r2=client->findAll(topic1,modelFa1(),query::Desc);
        BOOST_REQUIRE(!r2);
        std::vector<ObjectId> desc(oids1.rbegin(),oids1.rend());
        checkOids(r2.value(),desc);

        // the other topic is read on its own
        auto r3=client->findAll(topic2,modelFa1());
        BOOST_REQUIRE(!r3);
        checkOids(r3.value(),oids2);
    };
    PrepareDbAndRun::eachPlugin(handler,"simple1.jsonc");
}

BOOST_AUTO_TEST_CASE(QueryWithoutALimitStopsAtTheDefaultLimit)
{
    init();
    auto s1=initSchema(modelFa1());

    auto handler=[&s1](std::shared_ptr<DbPlugin>, std::shared_ptr<Client> client)
    {
        setSchemaToClient(client,s1);

        Topic topic1{"topic1"};
        auto oids1=fill(client,topic1,ObjectCount);

        // the same query as findAll() builds, without its setLimit(0): find() and count() stop at the default limit
        auto q1=makeQuery(oidIdx(),query::where(object::_id,query::gte,query::First,query::Asc),topic1);
        auto r1=client->find(modelFa1(),q1);
        BOOST_REQUIRE(!r1);
        BOOST_CHECK_EQUAL(r1->size(),IndexQuery::defaultLimit());
        auto c1=client->count(modelFa1(),q1);
        BOOST_REQUIRE(!c1);
        BOOST_CHECK_EQUAL(c1.value(),IndexQuery::defaultLimit());

        // limit 0: no limit
        auto q2=makeQuery(oidIdx(),query::where(object::_id,query::gte,query::First,query::Asc),topic1);
        q2.setLimit(0);
        auto r2=client->find(modelFa1(),q2);
        BOOST_REQUIRE(!r2);
        checkOids(r2.value(),oids1);
        auto c2=client->count(modelFa1(),q2);
        BOOST_REQUIRE(!c2);
        BOOST_CHECK_EQUAL(c2.value(),ObjectCount);
    };
    PrepareDbAndRun::eachPlugin(handler,"simple1.jsonc");
}

BOOST_AUTO_TEST_SUITE_END()
