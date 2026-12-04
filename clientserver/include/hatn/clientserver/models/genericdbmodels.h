/*
    Copyright (c) 2024 - current, Evgeny Sidorov (decfile.com), All rights reserved.

    {{LICENSE}}
*/

/****************************************************************************/
/*

*/
/** @file clientserver/models/genericdbmodels.h
  */

/****************************************************************************/

#ifndef HATNCLIENTSERVERGENERICDBMODELS_H
#define HATNCLIENTSERVERGENERICDBMODELS_H

#include <hatn/db/object.h>
#include <hatn/db/model.h>

#include <hatn/clientserver/clientserver.h>
#include <hatn/clientserver/models/oid.h>
#include <hatn/clientserver/models/expire.h>
#include <hatn/clientserver/models/revision.h>

HATN_CLIENT_SERVER_NAMESPACE_BEGIN

//! @note version and index are listed although they are never set: they are part of the stored key layout.
//! Do not remove them without reindexing every collection that uses this index.
HATN_DB_UNIQUE_INDEX(uidIdx,with_uid_idx::ids,
                     HATN_DB_NAMESPACE::nested(with_uid::uid,uid::version),
                     HATN_DB_NAMESPACE::nested(with_uid::uid,uid::index))
HATN_DB_INDEX(parentUidIdx,with_parent_idx::parent_ids)
HATN_DB_INDEX(revisionIdx,with_revision::revision)
HATN_DB_INDEX(parentIdx,with_parent::parent_oid,with_parent::parent_topic)

HATN_CLIENT_SERVER_NAMESPACE_END

#endif // HATNCLIENTSERVERGENERICDBMODELS_H
