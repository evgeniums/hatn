/*
    Copyright (c) 2024 - current, Evgeny Sidorov (decfile.com), All rights reserved.

    {{LICENSE}}
*/

/****************************************************************************/
/*

*/
/** @file clientserver/auth/signingenerationstore.h
  *
  * Where the sign-in generation of a login is kept (sign-in v2, hss version 2).
  *
  * The generation changes at every sign-in, so that a copy of a client's data can be told from the original: the
  * one that did not make the last sign-in holds an old value and is refused by the server. Two sign-ins of one login
  * must therefore never run at the same time, and a new generation must be stored durably before the access token
  * that came with it is used. An implementation of these interfaces provides both.
  */

/****************************************************************************/

#ifndef HATNSIGNINGENERATIONSTORE_H
#define HATNSIGNINGENERATIONSTORE_H

#include <functional>
#include <memory>

#include <hatn/common/error.h>
#include <hatn/common/bytearray.h>
#include <hatn/common/sharedptr.h>
#include <hatn/common/taskcontext.h>

#include <hatn/clientserver/clientserver.h>

HATN_CLIENT_SERVER_NAMESPACE_BEGIN

//! One sign-in's turn on the generation of a login. While it exists, no other sign-in of the login may begin.
//! Destroying it ends the turn and never saves.
class SigninGenerationTurn
{
    public:

        using SaveCb=std::function<void (common::SharedPtr<common::TaskContext> ctx, const Error& ec)>;

        SigninGenerationTurn()=default;
        virtual ~SigninGenerationTurn()=default;

        SigninGenerationTurn(const SigninGenerationTurn&)=delete;
        SigninGenerationTurn(SigninGenerationTurn&&)=delete;
        SigninGenerationTurn& operator=(const SigninGenerationTurn&)=delete;
        SigninGenerationTurn& operator=(SigninGenerationTurn&&)=delete;

        //! The stored generation, read when the turn began. Empty: the login has none yet.
        virtual const common::ByteArray& generation() const noexcept=0;

        /**
         * @brief Store newGeneration durably, replacing the stored one, then call cb once.
         *
         * Called at most once per turn: only after the server's signature was checked, and only with a non-empty
         * value. The access token of the sign-in is not used unless cb reports success. cb may run on any thread.
         */
        virtual void save(
            common::SharedPtr<common::TaskContext> ctx,
            common::ByteArray newGeneration,
            SaveCb cb
        )=0;
};

//! Keeps the sign-in generation of one login.
class SigninGenerationStore
{
    public:

        using BeginCb=std::function<void (common::SharedPtr<common::TaskContext> ctx,
                                          const Error& ec,
                                          std::shared_ptr<SigninGenerationTurn> turn)>;

        SigninGenerationStore()=default;
        virtual ~SigninGenerationStore()=default;

        SigninGenerationStore(const SigninGenerationStore&)=delete;
        SigninGenerationStore(SigninGenerationStore&&)=delete;
        SigninGenerationStore& operator=(const SigninGenerationStore&)=delete;
        SigninGenerationStore& operator=(SigninGenerationStore&&)=delete;

        /**
         * @brief Wait for the login's turn, read the stored generation, then call cb once.
         *
         * A sign-in of the login may be running: cb is called when it is over, without blocking a thread meanwhile.
         * A login that has no generation stored yet is not an error, the generation of the turn is empty. An error
         * fails the sign-in: it is never replaced by an empty generation. cb may run on any thread.
         */
        virtual void begin(
            common::SharedPtr<common::TaskContext> ctx,
            BeginCb cb
        )=0;
};

HATN_CLIENT_SERVER_NAMESPACE_END

#endif // HATNSIGNINGENERATIONSTORE_H
