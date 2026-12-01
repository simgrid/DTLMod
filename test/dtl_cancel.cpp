/* Copyright (c) 2026. The SWAT Team. All rights reserved.          */

/* This program is free software; you can redistribute it and/or modify it
 * under the terms of the license (GNU LGPL) which comes with this package. */

#include <array>
#include <gtest/gtest.h>

#include <fsmod/FileSystem.hpp>
#include <fsmod/JBODStorage.hpp>
#include <fsmod/OneDiskStorage.hpp>

#include <simgrid/s4u/Actor.hpp>
#include <simgrid/s4u/Engine.hpp>
#include <simgrid/s4u/Host.hpp>
#include <simgrid/s4u/Io.hpp>

#include "./test_util.hpp"
#include "dtlmod/DTL.hpp"
#include "dtlmod/DTLException.hpp"

XBT_LOG_NEW_DEFAULT_CATEGORY(dtlmod_test_cancel, "Logging category for this dtlmod test");

namespace sg4  = simgrid::s4u;
namespace sgfs = simgrid::fsmod;

class DTLCancelTest : public ::testing::Test {
public:
  DTLCancelTest() = default;

  sg4::NetZone* add_cluster(sg4::NetZone* root, const std::string& suffix, const int num_hosts)
  {
    auto* cluster = root->add_netzone_star("cluster" + suffix);
    cluster->set_gateway(cluster->add_router("cluster" + suffix + "-router"));
    auto* backbone = cluster->add_link("backbone" + suffix, "100Gbps")->set_latency("100us");
    for (int i = 0; i < num_hosts; i++) {
      std::string name = "host-" + std::to_string(i) + suffix;
      const auto* host = cluster->add_host(name, "1Gf");
      const auto* link = cluster->add_link(name + "_link", "10Gbps")->set_latency("10us");
      cluster->add_route(host, nullptr, {link, backbone});
    }
    cluster->seal();
    return cluster;
  }

  void setup_staging_platform()
  {
    auto* root         = sg4::Engine::get_instance()->get_netzone_root();
    auto* internet     = root->add_link("internet", "500MBps")->set_latency("1ms");
    auto* prod_cluster = add_cluster(root, ".prod", 4);
    auto* cons_cluster = add_cluster(root, ".cons", 4);
    root->add_route(prod_cluster, cons_cluster, {internet});
    root->seal();
    dtlmod::DTL::create();
  }

  void setup_slow_staging_platform()
  {
    auto* root         = sg4::Engine::get_instance()->get_netzone_root();
    auto* internet     = root->add_link("internet", "1MBps")->set_latency("1ms");
    auto* prod_cluster = add_cluster(root, ".prod", 4);
    auto* cons_cluster = add_cluster(root, ".cons", 4);
    root->add_route(prod_cluster, cons_cluster, {internet});
    root->seal();
    dtlmod::DTL::create();
  }

  void setup_slow_file_platform()
  {
    sg4::NetZone* cluster = sg4::Engine::get_instance()->get_netzone_root()->add_netzone_star("cluster");
    auto pfs_server       = cluster->add_host("pfs_server", "1Gf");
    std::vector<sg4::Disk*> pfs_disks;
    for (int i = 0; i < 4; i++)
      pfs_disks.push_back(pfs_server->add_disk("pfs_disk" + std::to_string(i), "1MBps", "1MBps"));
    auto remote_storage = sgfs::JBODStorage::create("pfs_storage", pfs_disks);
    remote_storage->set_raid_level(sgfs::JBODStorage::RAID::RAID5);

    std::vector<std::shared_ptr<sgfs::OneDiskStorage>> local_storages;
    for (int i = 0; i < 4; i++) {
      std::string hostname = "node-" + std::to_string(i);
      auto* host           = cluster->add_host(hostname, "1Gf");
      auto* disk           = host->add_disk(hostname + "_disk", "1MBps", "1MBps");
      local_storages.push_back(sgfs::OneDiskStorage::create(hostname + "_local_storage", disk));
      std::string linkname = "link_" + std::to_string(i);
      auto* link_up        = cluster->add_link(linkname + "_UP", "1Gbps");
      auto* link_down      = cluster->add_link(linkname + "_DOWN", "1Gbps");
      auto* loopback =
          cluster->add_link(hostname + "_loopback", "10Gbps")->set_sharing_policy(sg4::Link::SharingPolicy::FATPIPE);
      cluster->add_route(host, nullptr, {sg4::LinkInRoute(link_up)}, false);
      cluster->add_route(nullptr, host, {sg4::LinkInRoute(link_down)}, false);
      cluster->add_route(host, host, {loopback});
    }
    cluster->seal();

    auto my_fs = sgfs::FileSystem::create("my_fs");
    sgfs::FileSystem::register_file_system(cluster, my_fs);
    my_fs->mount_partition("/pfs/", remote_storage, "500TB");
    for (int i = 0; i < 4; i++)
      my_fs->mount_partition("/node-" + std::to_string(i) + "/scratch/", local_storages.at(i), "1TB");

    dtlmod::DTL::create();
  }

  void setup_file_platform()
  {
    sg4::NetZone* cluster = sg4::Engine::get_instance()->get_netzone_root()->add_netzone_star("cluster");
    auto pfs_server       = cluster->add_host("pfs_server", "1Gf");
    std::vector<sg4::Disk*> pfs_disks;
    for (int i = 0; i < 4; i++)
      pfs_disks.push_back(pfs_server->add_disk("pfs_disk" + std::to_string(i), "2.5GBps", "1.2GBps"));
    auto remote_storage = sgfs::JBODStorage::create("pfs_storage", pfs_disks);
    remote_storage->set_raid_level(sgfs::JBODStorage::RAID::RAID5);

    std::vector<std::shared_ptr<sgfs::OneDiskStorage>> local_storages;
    for (int i = 0; i < 4; i++) {
      std::string hostname = "node-" + std::to_string(i);
      auto* host           = cluster->add_host(hostname, "1Gf");
      auto* disk           = host->add_disk(hostname + "_disk", "5.5GBps", "2.1GBps");
      local_storages.push_back(sgfs::OneDiskStorage::create(hostname + "_local_storage", disk));
      std::string linkname = "link_" + std::to_string(i);
      auto* link_up        = cluster->add_link(linkname + "_UP", "1Gbps");
      auto* link_down      = cluster->add_link(linkname + "_DOWN", "1Gbps");
      auto* loopback =
          cluster->add_link(hostname + "_loopback", "10Gbps")->set_sharing_policy(sg4::Link::SharingPolicy::FATPIPE);
      cluster->add_route(host, nullptr, {sg4::LinkInRoute(link_up)}, false);
      cluster->add_route(nullptr, host, {sg4::LinkInRoute(link_down)}, false);
      cluster->add_route(host, host, {loopback});
    }
    cluster->seal();

    auto my_fs = sgfs::FileSystem::create("my_fs");
    sgfs::FileSystem::register_file_system(cluster, my_fs);
    my_fs->mount_partition("/pfs/", remote_storage, "500TB");
    for (int i = 0; i < 4; i++)
      my_fs->mount_partition("/node-" + std::to_string(i) + "/scratch/", local_storages.at(i), "1TB");

    dtlmod::DTL::create();
  }
  // A publisher writes a 8MB Variable in a single transaction on node-0's slow local disk (8s), that a subscriber then
  // reads back (8s more). A canceller cancels that transaction at cancel_time. Whether the subscriber's
  // end_transaction() threw a TransactionCanceledException is reported in sub_canceled, to be checked once the
  // simulation is over: an assertion in the actor would not run (and thus not fail) if the subscriber blocked.
  static void cancel_while_subscriber_reads(double cancel_time, bool& sub_canceled)
  {
    sg4::Host::by_name("node-0")->add_actor("PubTestActor", [cancel_time]() {
      auto dtl    = dtlmod::DTL::connect();
      auto stream = dtl->add_stream("my-output");
      stream->set_transport_method(dtlmod::Transport::Method::File);
      stream->set_engine_type(dtlmod::Engine::Type::File);
      auto var    = stream->define_variable("var", {1000, 1000}, {0, 0}, {1000, 1000}, sizeof(double));
      auto engine = stream->open("cluster:my_fs:/node-0/scratch/my-output", dtlmod::Stream::Mode::Publish);

      sg4::Host::by_name("node-2")->add_actor("Canceller", [engine, cancel_time]() {
        sg4::this_actor::sleep_for(cancel_time);
        XBT_INFO("Cancelling the transaction");
        engine->cancel_transaction(engine->get_current_transaction());
      });

      ASSERT_NO_THROW(engine->begin_transaction());
      ASSERT_NO_THROW(engine->put(var));
      ASSERT_NO_THROW(engine->end_transaction());
      sg4::this_actor::sleep_for(20.0); // stay alive until the transaction is canceled
      dtlmod::DTL::disconnect();
    });

    sg4::Host::by_name("node-1")->add_actor("SubTestActor", [&sub_canceled]() {
      auto dtl     = dtlmod::DTL::connect();
      auto stream  = dtl->add_stream("my-output");
      auto engine  = stream->open("cluster:my_fs:/node-0/scratch/my-output", dtlmod::Stream::Mode::Subscribe);
      auto var_sub = stream->inquire_variable("var");
      engine->begin_transaction();
      engine->get(var_sub);
      XBT_INFO("End T1 (will block waiting for the writes, then for the reads on the slow disk)");
      try {
        engine->end_transaction();
      } catch (const dtlmod::TransactionCanceledException&) {
        XBT_INFO("Subscriber caught TransactionCanceledException in T1 end_transaction() as expected");
        sub_canceled = true;
      }
      dtlmod::DTL::disconnect();
    });
  }
};

// Publisher is stuck in begin_transaction() waiting for a subscriber that never shows up.
// An external canceller fires after 0.5s, unblocking the publisher with TransactionCanceledException.
// The subscriber registers but sleeps past the cancellation point, then gets TransactionCanceledException
// immediately on its own begin_transaction() because canceled_ is already true.
TEST_F(DTLCancelTest, CancelStagingTransaction_WaitingForSubscriber_MQ)
{
  DO_TEST_WITH_FORK([this]() {
    this->setup_staging_platform();
    auto* pub_host  = sg4::Host::by_name("host-0.prod");
    auto* sub_host  = sg4::Host::by_name("host-0.cons");
    auto* wdog_host = sg4::Host::by_name("host-1.prod");

    pub_host->add_actor("PubTestActor", [wdog_host]() {
      auto dtl    = dtlmod::DTL::connect();
      auto stream = dtl->add_stream("my-output");
      stream->set_engine_type(dtlmod::Engine::Type::Staging);
      stream->set_transport_method(dtlmod::Transport::Method::MQ);
      auto var    = stream->define_variable("var", {1000, 1000}, {0, 0}, {1000, 1000}, sizeof(double));
      auto engine = stream->open("my-output", dtlmod::Stream::Mode::Publish);

      wdog_host->add_actor("Canceller", [engine]() {
        sg4::this_actor::sleep_for(0.5);
        XBT_INFO("Cancelling the transaction");
        engine->cancel_transaction(engine->get_current_transaction());
      });

      XBT_INFO("Begin transaction (will block waiting for subscriber)");
      ASSERT_THROW(engine->begin_transaction(), dtlmod::TransactionCanceledException);
      XBT_INFO("Publisher caught TransactionCanceledException as expected");
      dtlmod::DTL::disconnect();
    });

    sub_host->add_actor("SubTestActor", []() {
      auto dtl     = dtlmod::DTL::connect();
      auto stream  = dtl->add_stream("my-output");
      auto engine  = stream->open("my-output", dtlmod::Stream::Mode::Subscribe);
      auto var_sub = stream->inquire_variable("var");

      sg4::this_actor::sleep_for(2.0); // sleep past the cancellation point
      XBT_INFO("Begin transaction (canceled_ already true)");
      ASSERT_THROW(engine->begin_transaction(), dtlmod::TransactionCanceledException);
      XBT_INFO("Subscriber caught TransactionCanceledException as expected");
      dtlmod::DTL::disconnect();
    });

    ASSERT_NO_THROW(sg4::Engine::get_instance()->run());
  });
}

// Same scenario with Mailbox transport.
TEST_F(DTLCancelTest, CancelStagingTransaction_WaitingForSubscriber_Mailbox)
{
  DO_TEST_WITH_FORK([this]() {
    this->setup_staging_platform();
    auto* pub_host  = sg4::Host::by_name("host-0.prod");
    auto* sub_host  = sg4::Host::by_name("host-0.cons");
    auto* wdog_host = sg4::Host::by_name("host-1.prod");

    pub_host->add_actor("PubTestActor", [wdog_host]() {
      auto dtl    = dtlmod::DTL::connect();
      auto stream = dtl->add_stream("my-output");
      stream->set_engine_type(dtlmod::Engine::Type::Staging);
      stream->set_transport_method(dtlmod::Transport::Method::Mailbox);
      auto var    = stream->define_variable("var", {1000, 1000}, {0, 0}, {1000, 1000}, sizeof(double));
      auto engine = stream->open("my-output", dtlmod::Stream::Mode::Publish);

      wdog_host->add_actor("Canceller", [engine]() {
        sg4::this_actor::sleep_for(0.5);
        XBT_INFO("Cancelling the transaction");
        engine->cancel_transaction(engine->get_current_transaction());
      });

      XBT_INFO("Begin transaction (will block waiting for subscriber)");
      ASSERT_THROW(engine->begin_transaction(), dtlmod::TransactionCanceledException);
      XBT_INFO("Publisher caught TransactionCanceledException as expected");
      dtlmod::DTL::disconnect();
    });

    sub_host->add_actor("SubTestActor", []() {
      auto dtl     = dtlmod::DTL::connect();
      auto stream  = dtl->add_stream("my-output");
      auto engine  = stream->open("my-output", dtlmod::Stream::Mode::Subscribe);
      auto var_sub = stream->inquire_variable("var");

      sg4::this_actor::sleep_for(2.0);
      XBT_INFO("Begin transaction (canceled_ already true)");
      ASSERT_THROW(engine->begin_transaction(), dtlmod::TransactionCanceledException);
      XBT_INFO("Subscriber caught TransactionCanceledException as expected");
      dtlmod::DTL::disconnect();
    });

    ASSERT_NO_THROW(sg4::Engine::get_instance()->run());
  });
}

// Subscriber is stuck in begin_transaction() waiting for the publisher to start a transaction.
// Publisher opens the stream but never calls begin_transaction().
// Canceller fires after 0.5s, unblocking the subscriber.
// Publisher then gets TransactionCanceledException immediately on its begin_transaction().
TEST_F(DTLCancelTest, CancelStagingTransaction_WaitingForPublisher_MQ)
{
  DO_TEST_WITH_FORK([this]() {
    this->setup_staging_platform();
    auto* pub_host  = sg4::Host::by_name("host-0.prod");
    auto* sub_host  = sg4::Host::by_name("host-0.cons");
    auto* wdog_host = sg4::Host::by_name("host-1.prod");

    pub_host->add_actor("PubTestActor", [wdog_host]() {
      auto dtl    = dtlmod::DTL::connect();
      auto stream = dtl->add_stream("my-output");
      stream->set_engine_type(dtlmod::Engine::Type::Staging);
      stream->set_transport_method(dtlmod::Transport::Method::MQ);
      auto var    = stream->define_variable("var", {1000, 1000}, {0, 0}, {1000, 1000}, sizeof(double));
      auto engine = stream->open("my-output", dtlmod::Stream::Mode::Publish);

      wdog_host->add_actor("Canceller", [engine]() {
        sg4::this_actor::sleep_for(0.5);
        XBT_INFO("Cancelling the transaction");
        engine->cancel_transaction(engine->get_current_transaction());
      });

      sg4::this_actor::sleep_for(2.0); // sleep past the cancellation point
      XBT_INFO("Begin transaction (canceled_ already true)");
      ASSERT_THROW(engine->begin_transaction(), dtlmod::TransactionCanceledException);
      XBT_INFO("Publisher caught TransactionCanceledException as expected");
      dtlmod::DTL::disconnect();
    });

    sub_host->add_actor("SubTestActor", []() {
      auto dtl     = dtlmod::DTL::connect();
      auto stream  = dtl->add_stream("my-output");
      auto engine  = stream->open("my-output", dtlmod::Stream::Mode::Subscribe);
      auto var_sub = stream->inquire_variable("var");

      XBT_INFO("Begin transaction (will block waiting for publisher to start a transaction)");
      ASSERT_THROW(engine->begin_transaction(), dtlmod::TransactionCanceledException);
      XBT_INFO("Subscriber caught TransactionCanceledException as expected");
      dtlmod::DTL::disconnect();
    });

    ASSERT_NO_THROW(sg4::Engine::get_instance()->run());
  });
}

// FileEngine: subscriber is stuck in begin_transaction() waiting for the publisher to complete a transaction.
// Publisher opens the stream and registers but never calls begin_transaction().
// Canceller fires after 0.5s, unblocking the subscriber.
TEST_F(DTLCancelTest, CancelFileEngineTransaction_WaitingForPublisher)
{
  DO_TEST_WITH_FORK([this]() {
    this->setup_file_platform();
    auto* pub_host  = sg4::Host::by_name("node-0");
    auto* sub_host  = sg4::Host::by_name("node-1");
    auto* wdog_host = sg4::Host::by_name("node-2");

    pub_host->add_actor("PubTestActor", [wdog_host]() {
      auto dtl    = dtlmod::DTL::connect();
      auto stream = dtl->add_stream("my-output");
      stream->set_transport_method(dtlmod::Transport::Method::File);
      stream->set_engine_type(dtlmod::Engine::Type::File);
      auto var    = stream->define_variable("var", {1000, 1000}, {0, 0}, {1000, 1000}, sizeof(double));
      auto engine = stream->open("cluster:my_fs:/node-0/scratch/my-output", dtlmod::Stream::Mode::Publish);

      wdog_host->add_actor("Canceller", [engine]() {
        sg4::this_actor::sleep_for(0.5);
        XBT_INFO("Cancelling the transaction");
        engine->cancel_transaction(engine->get_current_transaction());
      });

      sg4::this_actor::sleep_for(2.0); // sleep past the cancellation point
      XBT_INFO("Begin transaction (canceled_ already true)");
      ASSERT_THROW(engine->begin_transaction(), dtlmod::TransactionCanceledException);
      XBT_INFO("Publisher caught TransactionCanceledException as expected");
      dtlmod::DTL::disconnect();
    });

    sub_host->add_actor("SubTestActor", []() {
      auto dtl     = dtlmod::DTL::connect();
      auto stream  = dtl->add_stream("my-output");
      auto engine  = stream->open("cluster:my_fs:/node-0/scratch/my-output", dtlmod::Stream::Mode::Subscribe);
      auto var_sub = stream->inquire_variable("var");

      XBT_INFO("Begin transaction (will block waiting for publisher to complete a transaction)");
      ASSERT_THROW(engine->begin_transaction(), dtlmod::TransactionCanceledException);
      XBT_INFO("Subscriber caught TransactionCanceledException as expected");
      dtlmod::DTL::disconnect();
    });

    ASSERT_NO_THROW(sg4::Engine::get_instance()->run());
  });
}

// Both publisher and subscriber complete two transactions before the canceller fires.
// cancel_transaction(0) is a no-op because both sides have already advanced past transaction 0
// (i.e., both current_pub_transaction_id_ and current_sub_transaction_id_ are > 0).
// This exercises the get_current_sub_transaction_impl() path in the no-op guard of
// Engine::cancel_transaction() for the StagingEngine.
TEST_F(DTLCancelTest, CancelNoOp_BothSidesPastTransaction_StagingMQ)
{
  DO_TEST_WITH_FORK([this]() {
    this->setup_staging_platform();
    auto* pub_host  = sg4::Host::by_name("host-0.prod");
    auto* sub_host  = sg4::Host::by_name("host-0.cons");
    auto* wdog_host = sg4::Host::by_name("host-1.prod");

    pub_host->add_actor("PubTestActor", [wdog_host]() {
      auto dtl    = dtlmod::DTL::connect();
      auto stream = dtl->add_stream("my-output");
      stream->set_engine_type(dtlmod::Engine::Type::Staging);
      stream->set_transport_method(dtlmod::Transport::Method::MQ);
      auto var    = stream->define_variable("var", {100}, {0}, {100}, sizeof(double));
      auto engine = stream->open("my-output", dtlmod::Stream::Mode::Publish);

      wdog_host->add_actor("Canceller", [engine]() {
        sg4::this_actor::sleep_for(0.5);
        XBT_INFO("Both sides completed T1 and T2 at t=0; cancel_transaction(0) must be a no-op");
        ASSERT_NO_THROW(engine->cancel_transaction(0));
        XBT_INFO("cancel_transaction returned as a no-op as expected");
      });

      // Both T1 and T2 complete instantly with MQ; both current IDs are 2 before the canceller fires
      ASSERT_NO_THROW(engine->begin_transaction());
      ASSERT_NO_THROW(engine->end_transaction());
      ASSERT_NO_THROW(engine->begin_transaction());
      ASSERT_NO_THROW(engine->end_transaction());

      sg4::this_actor::sleep_for(2.0); // keep engine alive until canceller fires at 0.5s
      dtlmod::DTL::disconnect();
    });

    sub_host->add_actor("SubTestActor", []() {
      auto dtl    = dtlmod::DTL::connect();
      auto stream = dtl->add_stream("my-output");
      auto engine = stream->open("my-output", dtlmod::Stream::Mode::Subscribe);
      (void)stream->inquire_variable("var");

      ASSERT_NO_THROW(engine->begin_transaction());
      ASSERT_NO_THROW(engine->end_transaction());
      ASSERT_NO_THROW(engine->begin_transaction());
      ASSERT_NO_THROW(engine->end_transaction());
      dtlmod::DTL::disconnect();
    });

    ASSERT_NO_THROW(sg4::Engine::get_instance()->run());
  });
}

// Same scenario for the FileEngine: both sides complete two full transactions (including
// actual file I/O) so that both current_pub_transaction_id_ and current_sub_transaction_id_
// are > 0 when the canceller fires. cancel_transaction(0) must be a no-op and must call
// get_current_sub_transaction_impl() through the no-op guard of Engine::cancel_transaction().
TEST_F(DTLCancelTest, CancelNoOp_BothSidesPastTransaction_FileEngine)
{
  DO_TEST_WITH_FORK([this]() {
    this->setup_file_platform();
    auto* pub_host  = sg4::Host::by_name("node-0");
    auto* sub_host  = sg4::Host::by_name("node-1");
    auto* wdog_host = sg4::Host::by_name("node-2");

    pub_host->add_actor("PubTestActor", [wdog_host]() {
      auto dtl    = dtlmod::DTL::connect();
      auto stream = dtl->add_stream("my-output");
      stream->set_transport_method(dtlmod::Transport::Method::File);
      stream->set_engine_type(dtlmod::Engine::Type::File);
      auto var    = stream->define_variable("var", {100}, {0}, {100}, sizeof(double));
      auto engine = stream->open("cluster:my_fs:/node-0/scratch/my-output", dtlmod::Stream::Mode::Publish);

      wdog_host->add_actor("Canceller", [engine]() {
        sg4::this_actor::sleep_for(1.0);
        XBT_INFO("Both sides completed T1 and T2; cancel_transaction(0) must be a no-op");
        ASSERT_NO_THROW(engine->cancel_transaction(0));
        XBT_INFO("cancel_transaction returned as a no-op as expected");
      });

      ASSERT_NO_THROW(engine->begin_transaction());
      engine->put(var);
      ASSERT_NO_THROW(engine->end_transaction());
      ASSERT_NO_THROW(engine->begin_transaction());
      engine->put(var);
      ASSERT_NO_THROW(engine->end_transaction());

      sg4::this_actor::sleep_for(2.0); // keep engine alive until canceller fires at 1.0s
      dtlmod::DTL::disconnect();
    });

    sub_host->add_actor("SubTestActor", []() {
      auto dtl     = dtlmod::DTL::connect();
      auto stream  = dtl->add_stream("my-output");
      auto engine  = stream->open("cluster:my_fs:/node-0/scratch/my-output", dtlmod::Stream::Mode::Subscribe);
      auto var_sub = stream->inquire_variable("var");

      ASSERT_NO_THROW(engine->begin_transaction());
      engine->get(var_sub);
      ASSERT_NO_THROW(engine->end_transaction());
      ASSERT_NO_THROW(engine->begin_transaction());
      engine->get(var_sub);
      ASSERT_NO_THROW(engine->end_transaction());
      dtlmod::DTL::disconnect();
    });

    ASSERT_NO_THROW(sg4::Engine::get_instance()->run());
  });
}

// Publisher and subscriber are both engaged in a long Mailbox transfer (Mailbox simulates bandwidth; MQ does not).
// Publisher completes T1 end_transaction() (starting slow async Comms) then blocks in T2 begin_transaction()
// waiting for T1 sends to complete. Subscriber blocks in T1 end_transaction() waiting for receives.
// Canceller fires after 0.5s, unblocking both with TransactionCanceledException. It cancels the current transaction
// of the publisher, T2, but T1 is the one in flight: only T1 is canceled, and both then complete T2 normally.
TEST_F(DTLCancelTest, CancelStagingTransaction_MidTransaction_Mailbox)
{
  DO_TEST_WITH_FORK([this]() {
    this->setup_slow_staging_platform();
    auto* pub_host  = sg4::Host::by_name("host-0.prod");
    auto* sub_host  = sg4::Host::by_name("host-0.cons");
    auto* wdog_host = sg4::Host::by_name("host-1.prod");
    size_t t2_received = 0;

    pub_host->add_actor("PubTestActor", [wdog_host]() {
      auto dtl    = dtlmod::DTL::connect();
      auto stream = dtl->add_stream("my-output");
      stream->set_engine_type(dtlmod::Engine::Type::Staging);
      stream->set_transport_method(dtlmod::Transport::Method::Mailbox);
      auto var    = stream->define_variable("var", {1000, 1000}, {0, 0}, {1000, 1000}, sizeof(double));
      auto engine = stream->open("my-output", dtlmod::Stream::Mode::Publish);

      wdog_host->add_actor("Canceller", [engine]() {
        sg4::this_actor::sleep_for(0.5);
        XBT_INFO("Cancelling the transaction");
        engine->cancel_transaction(engine->get_current_transaction());
      });

      // T1: completes normally, starting slow async Comms over the 1MBps internet link
      engine->begin_transaction();
      engine->put(var);
      engine->end_transaction();

      // T2: blocks waiting for T1 Comms to drain -- canceled mid-transfer
      XBT_INFO("Begin T2 (will block waiting for T1 sends to complete over slow link)");
      ASSERT_THROW(engine->begin_transaction(), dtlmod::TransactionCanceledException);
      XBT_INFO("Publisher caught TransactionCanceledException in T2 begin_transaction() as expected");
      XBT_INFO("T2 was not canceled: carry on with it");
      ASSERT_NO_THROW(engine->begin_transaction());
      ASSERT_NO_THROW(engine->put(var));
      ASSERT_NO_THROW(engine->end_transaction());
      ASSERT_NO_THROW(engine->close());
      dtlmod::DTL::disconnect();
    });

    sub_host->add_actor("SubTestActor", [&t2_received]() {
      auto dtl     = dtlmod::DTL::connect();
      auto stream  = dtl->add_stream("my-output");
      auto engine  = stream->open("my-output", dtlmod::Stream::Mode::Subscribe);
      auto var_sub = stream->inquire_variable("var");

      // T1: blocks in end_transaction() waiting for slow receives -- canceled mid-transfer
      engine->begin_transaction();
      engine->get(var_sub);
      XBT_INFO("End T1 (will block waiting for receives over slow link)");
      ASSERT_THROW(engine->end_transaction(), dtlmod::TransactionCanceledException);
      XBT_INFO("Subscriber caught TransactionCanceledException in T1 end_transaction() as expected");
      XBT_INFO("T2 was not canceled: get it");
      ASSERT_NO_THROW(engine->begin_transaction());
      ASSERT_NO_THROW(engine->get(var_sub));
      ASSERT_NO_THROW(engine->end_transaction());
      t2_received = var_sub->get_local_size();
      ASSERT_NO_THROW(engine->close());
      dtlmod::DTL::disconnect();
    });

    ASSERT_NO_THROW(sg4::Engine::get_instance()->run());
    ASSERT_EQ(t2_received, 1000 * 1000 * sizeof(double));
  });
}

// Both sides close the engine while the data of T1 is still transferring over the slow link (8MB at 1MBps): the
// publisher right after its end_transaction(), the subscriber right after its get(), i.e., in the middle of T1.
// Engine::close() waits for these transfers to complete. The canceller fires at 0.5s, which releases both close()
// calls at that time, long before the transfer would have completed.
TEST_F(DTLCancelTest, CancelStagingTransaction_ClosingMidTransfer_Mailbox)
{
  DO_TEST_WITH_FORK([this]() {
    this->setup_slow_staging_platform();
    double pub_closed_at = -1;
    double sub_closed_at = -1;

    sg4::Host::by_name("host-0.prod")->add_actor("PubTestActor", [&pub_closed_at]() {
      auto dtl    = dtlmod::DTL::connect();
      auto stream = dtl->add_stream("my-output");
      stream->set_engine_type(dtlmod::Engine::Type::Staging);
      stream->set_transport_method(dtlmod::Transport::Method::Mailbox);
      auto var    = stream->define_variable("var", {1000, 1000}, {0, 0}, {1000, 1000}, sizeof(double));
      auto engine = stream->open("my-output", dtlmod::Stream::Mode::Publish);

      sg4::Host::by_name("host-1.prod")->add_actor("Canceller", [engine]() {
        sg4::this_actor::sleep_for(0.5);
        XBT_INFO("Cancelling the transaction");
        engine->cancel_transaction(engine->get_current_transaction());
      });

      engine->begin_transaction();
      engine->put(var);
      engine->end_transaction();
      XBT_INFO("Close the engine while the data is still being sent");
      engine->close();
      pub_closed_at = sg4::Engine::get_clock();
      dtlmod::DTL::disconnect();
    });

    sg4::Host::by_name("host-0.cons")->add_actor("SubTestActor", [&sub_closed_at]() {
      auto dtl     = dtlmod::DTL::connect();
      auto stream  = dtl->add_stream("my-output");
      auto engine  = stream->open("my-output", dtlmod::Stream::Mode::Subscribe);
      auto var_sub = stream->inquire_variable("var");
      engine->begin_transaction();
      engine->get(var_sub);
      XBT_INFO("Close the engine in the middle of the transaction, while the data is still being received");
      engine->close();
      sub_closed_at = sg4::Engine::get_clock();
      dtlmod::DTL::disconnect();
    });

    ASSERT_NO_THROW(sg4::Engine::get_instance()->run());
    ASSERT_DOUBLE_EQ(pub_closed_at, 0.5);
    ASSERT_DOUBLE_EQ(sub_closed_at, 0.5);
  });
}

// Publisher begins T1 and then sleeps (simulating slow computation before end_transaction).
// Subscriber connects and immediately calls begin_transaction(), which blocks waiting for the publisher
// to signal pub_transaction_completed.
// Canceller fires during that wait, unblocking the subscriber with TransactionCanceledException. As T1 is aborted for
// everyone, the put() the publisher makes after its computation does nothing (instead of waiting for requests that
// will never come), and the publisher gets a TransactionCanceledException when it ends T1.
TEST_F(DTLCancelTest, CancelStagingTransaction_SubWaitingForPubToEndTx_MQ)
{
  DO_TEST_WITH_FORK([this]() {
    this->setup_staging_platform();
    auto* pub_host  = sg4::Host::by_name("host-0.prod");
    auto* sub_host  = sg4::Host::by_name("host-0.cons");
    auto* wdog_host = sg4::Host::by_name("host-1.prod");

    pub_host->add_actor("PubTestActor", [wdog_host]() {
      auto dtl    = dtlmod::DTL::connect();
      auto stream = dtl->add_stream("my-output");
      stream->set_engine_type(dtlmod::Engine::Type::Staging);
      stream->set_transport_method(dtlmod::Transport::Method::MQ);
      auto var    = stream->define_variable("var", {100}, {0}, {100}, sizeof(double));
      auto engine = stream->open("my-output", dtlmod::Stream::Mode::Publish);

      wdog_host->add_actor("Canceller", [engine]() {
        sg4::this_actor::sleep_for(0.5);
        XBT_INFO("Cancelling the transaction");
        engine->cancel_transaction(engine->get_current_transaction());
      });

      ASSERT_NO_THROW(engine->begin_transaction());
      sg4::this_actor::sleep_for(2.0); // hold T1 open long enough for sub to block on it
      ASSERT_NO_THROW(engine->put(var));
      ASSERT_THROW(engine->end_transaction(), dtlmod::TransactionCanceledException);
      dtlmod::DTL::disconnect();
    });

    sub_host->add_actor("SubTestActor", []() {
      auto dtl                      = dtlmod::DTL::connect();
      auto stream                   = dtl->add_stream("my-output");
      auto engine                   = stream->open("my-output", dtlmod::Stream::Mode::Subscribe);
      [[maybe_unused]] auto var_sub = stream->inquire_variable("var");

      XBT_INFO("Subscriber calling begin_transaction() — will block waiting for pub to end T1");
      ASSERT_THROW(engine->begin_transaction(), dtlmod::TransactionCanceledException);
      XBT_INFO("Subscriber caught TransactionCanceledException as expected");
      dtlmod::DTL::disconnect();
    });

    ASSERT_NO_THROW(sg4::Engine::get_instance()->run());
  });
}

// Same scenario, but the publisher puts its Variable before computing, i.e., before the cancellation: it already waits
// for the put requests of the subscriber when the transaction is canceled. When it ends T1, it must not wait for these
// requests anymore and must get a TransactionCanceledException.
TEST_F(DTLCancelTest, CancelStagingTransaction_PubPutBeforeCancel_MQ)
{
  DO_TEST_WITH_FORK([this]() {
    this->setup_staging_platform();
    bool pub_canceled = false;
    bool sub_canceled = false;

    sg4::Host::by_name("host-0.prod")->add_actor("PubTestActor", [&pub_canceled]() {
      auto dtl    = dtlmod::DTL::connect();
      auto stream = dtl->add_stream("my-output");
      stream->set_engine_type(dtlmod::Engine::Type::Staging);
      stream->set_transport_method(dtlmod::Transport::Method::MQ);
      auto var    = stream->define_variable("var", {100}, {0}, {100}, sizeof(double));
      auto engine = stream->open("my-output", dtlmod::Stream::Mode::Publish);

      sg4::Host::by_name("host-1.prod")->add_actor("Canceller", [engine]() {
        sg4::this_actor::sleep_for(0.5);
        XBT_INFO("Cancelling the transaction");
        engine->cancel_transaction(engine->get_current_transaction());
      });

      engine->begin_transaction();
      engine->put(var);
      sg4::this_actor::sleep_for(2.0); // compute while T1 gets canceled
      try {
        engine->end_transaction();
      } catch (const dtlmod::TransactionCanceledException&) {
        XBT_INFO("Publisher caught TransactionCanceledException when ending T1, as expected");
        pub_canceled = true;
      }
      dtlmod::DTL::disconnect();
    });

    sg4::Host::by_name("host-0.cons")->add_actor("SubTestActor", [&sub_canceled]() {
      auto dtl                      = dtlmod::DTL::connect();
      auto stream                   = dtl->add_stream("my-output");
      auto engine                   = stream->open("my-output", dtlmod::Stream::Mode::Subscribe);
      [[maybe_unused]] auto var_sub = stream->inquire_variable("var");
      try {
        engine->begin_transaction();
      } catch (const dtlmod::TransactionCanceledException&) {
        XBT_INFO("Subscriber caught TransactionCanceledException as expected");
        sub_canceled = true;
      }
      dtlmod::DTL::disconnect();
    });

    ASSERT_NO_THROW(sg4::Engine::get_instance()->run());
    ASSERT_TRUE(pub_canceled);
    ASSERT_TRUE(sub_canceled);
  });
}

// Subscriber sleeps past an already-fired cancellation, then calls begin_transaction().
// FileEngine line 195: the early-exit check fires immediately on begin_sub_transaction()
// because canceled_transaction_id_ is already set before the subscriber enters.
TEST_F(DTLCancelTest, CancelFileEngineTransaction_SubAlreadyCanceled)
{
  DO_TEST_WITH_FORK([this]() {
    this->setup_file_platform();
    auto* pub_host  = sg4::Host::by_name("node-0");
    auto* sub_host  = sg4::Host::by_name("node-1");
    auto* wdog_host = sg4::Host::by_name("node-2");

    pub_host->add_actor("PubTestActor", [wdog_host]() {
      auto dtl    = dtlmod::DTL::connect();
      auto stream = dtl->add_stream("my-output");
      stream->set_transport_method(dtlmod::Transport::Method::File);
      stream->set_engine_type(dtlmod::Engine::Type::File);
      [[maybe_unused]] auto var = stream->define_variable("var", {100}, {0}, {100}, sizeof(double));
      auto engine = stream->open("cluster:my_fs:/node-0/scratch/my-output", dtlmod::Stream::Mode::Publish);

      wdog_host->add_actor("Canceller", [engine]() {
        sg4::this_actor::sleep_for(0.5);
        XBT_INFO("Cancelling the transaction");
        engine->cancel_transaction(engine->get_current_transaction());
      });

      sg4::this_actor::sleep_for(3.0);
      dtlmod::DTL::disconnect();
    });

    sub_host->add_actor("SubTestActor", []() {
      auto dtl    = dtlmod::DTL::connect();
      auto stream = dtl->add_stream("my-output");
      auto engine = stream->open("cluster:my_fs:/node-0/scratch/my-output", dtlmod::Stream::Mode::Subscribe);
      [[maybe_unused]] auto var_sub = stream->inquire_variable("var");

      sg4::this_actor::sleep_for(2.0); // sleep past the cancellation point
      XBT_INFO("Subscriber calling begin_transaction() after cancellation already fired");
      ASSERT_THROW(engine->begin_transaction(), dtlmod::TransactionCanceledException);
      XBT_INFO("Subscriber caught TransactionCanceledException as expected");
      dtlmod::DTL::disconnect();
    });

    ASSERT_NO_THROW(sg4::Engine::get_instance()->run());
  });
}

// Publisher does T1 (put on slow disk), then immediately starts T2 begin_transaction(),
// which blocks waiting for T1 write activities to complete (FileEngine line 123).
// Canceller fires at 1s while writes are still in flight, unblocking publisher with
// TransactionCanceledException on T2 begin_transaction().
TEST_F(DTLCancelTest, CancelFileEngineTransaction_PubMidWrite)
{
  DO_TEST_WITH_FORK([this]() {
    this->setup_slow_file_platform();
    auto* pub_host  = sg4::Host::by_name("node-0");
    auto* wdog_host = sg4::Host::by_name("node-1");

    pub_host->add_actor("PubTestActor", [wdog_host]() {
      auto dtl    = dtlmod::DTL::connect();
      auto stream = dtl->add_stream("my-output");
      stream->set_transport_method(dtlmod::Transport::Method::File);
      stream->set_engine_type(dtlmod::Engine::Type::File);
      auto var    = stream->define_variable("var", {1000, 1000}, {0, 0}, {1000, 1000}, sizeof(double));
      auto engine = stream->open("cluster:my_fs:/node-0/scratch/my-output", dtlmod::Stream::Mode::Publish);

      wdog_host->add_actor("Canceller", [engine]() {
        sg4::this_actor::sleep_for(1.0);
        XBT_INFO("Cancelling the transaction");
        engine->cancel_transaction(engine->get_current_transaction());
      });

      // T1: begin + put (starts slow async writes), then end_transaction (returns immediately)
      ASSERT_NO_THROW(engine->begin_transaction());
      ASSERT_NO_THROW(engine->put(var));
      ASSERT_NO_THROW(engine->end_transaction());

      // T2: blocks waiting for T1 writes to finish on slow disk — canceled while waiting
      XBT_INFO("Begin T2 (will block waiting for T1 writes to complete on slow disk)");
      ASSERT_THROW(engine->begin_transaction(), dtlmod::TransactionCanceledException);
      XBT_INFO("Publisher caught TransactionCanceledException in T2 begin_transaction() as expected");
      dtlmod::DTL::disconnect();
    });

    ASSERT_NO_THROW(sg4::Engine::get_instance()->run());
  });
}

// Publisher does T1 on slow disk; subscriber's end_sub_transaction() blocks waiting for the
// publisher's writes to complete (FileEngine lines 234-237: pub_activities_completed CV wait).
// Canceller fires at 1s while writes are still in flight, unblocking subscriber with
// TransactionCanceledException.
TEST_F(DTLCancelTest, CancelFileEngineTransaction_SubWaitingForPubWrites)
{
  DO_TEST_WITH_FORK([this]() {
    this->setup_slow_file_platform();
    auto* pub_host  = sg4::Host::by_name("node-0");
    auto* sub_host  = sg4::Host::by_name("node-1");
    auto* wdog_host = sg4::Host::by_name("node-2");

    pub_host->add_actor("PubTestActor", [wdog_host]() {
      auto dtl    = dtlmod::DTL::connect();
      auto stream = dtl->add_stream("my-output");
      stream->set_transport_method(dtlmod::Transport::Method::File);
      stream->set_engine_type(dtlmod::Engine::Type::File);
      auto var    = stream->define_variable("var", {1000, 1000}, {0, 0}, {1000, 1000}, sizeof(double));
      auto engine = stream->open("cluster:my_fs:/node-0/scratch/my-output", dtlmod::Stream::Mode::Publish);

      wdog_host->add_actor("Canceller", [engine]() {
        sg4::this_actor::sleep_for(1.0);
        XBT_INFO("Cancelling the transaction");
        engine->cancel_transaction(engine->get_current_transaction());
      });

      ASSERT_NO_THROW(engine->begin_transaction());
      ASSERT_NO_THROW(engine->put(var));
      ASSERT_NO_THROW(engine->end_transaction());
      sg4::this_actor::sleep_for(5.0);
      dtlmod::DTL::disconnect();
    });

    sub_host->add_actor("SubTestActor", []() {
      auto dtl     = dtlmod::DTL::connect();
      auto stream  = dtl->add_stream("my-output");
      auto engine  = stream->open("cluster:my_fs:/node-0/scratch/my-output", dtlmod::Stream::Mode::Subscribe);
      auto var_sub = stream->inquire_variable("var");

      // T1: begin and get succeed; end_transaction blocks waiting for pub writes — canceled there
      ASSERT_NO_THROW(engine->begin_transaction());
      ASSERT_NO_THROW(engine->get(var_sub));
      XBT_INFO("End T1 (will block waiting for pub writes to complete on slow disk)");
      ASSERT_THROW(engine->end_transaction(), dtlmod::TransactionCanceledException);
      XBT_INFO("Subscriber caught TransactionCanceledException in T1 end_transaction() as expected");
      dtlmod::DTL::disconnect();
    });

    ASSERT_NO_THROW(sg4::Engine::get_instance()->run());
  });
}

// Publisher writes 8MB to node-0's slow local disk (1MBps), which takes 8s. The subscriber then reads them back, which
// takes another 8s. The canceller fires at 12s, i.e., during the reads: the read activities are canceled and the
// subscriber's end_transaction() throws a TransactionCanceledException. Cancelling before 8s would release the
// subscriber while it waits for the writes instead (see CancelFileEngineTransaction_SubWaitingForPubWrites).
TEST_F(DTLCancelTest, CancelFileEngineTransaction_SubMidRead)
{
  DO_TEST_WITH_FORK([this]() {
    this->setup_slow_file_platform();
    bool sub_canceled = false;
    cancel_while_subscriber_reads(12.0, sub_canceled);
    ASSERT_NO_THROW(sg4::Engine::get_instance()->run());
    ASSERT_TRUE(sub_canceled);
  });
}

// Same scenario, but the canceller fires at 16s, exactly when the reads complete. The subscriber is woken up by the
// completion of its reads, but the canceller runs first: the reads were not canceled, yet the transaction is. The
// subscriber's end_transaction() must still throw a TransactionCanceledException.
TEST_F(DTLCancelTest, CancelFileEngineTransaction_SubReadsCompleteWhenCanceled)
{
  DO_TEST_WITH_FORK([this]() {
    this->setup_slow_file_platform();
    bool sub_canceled = false;
    cancel_while_subscriber_reads(16.0, sub_canceled);
    ASSERT_NO_THROW(sg4::Engine::get_instance()->run());
    ASSERT_TRUE(sub_canceled);
  });
}

// Regression test for the cancellation of an ActivitySet holding more than one activity.
//
// Four publishers own a quarter of the variable each, so the single subscriber posts four receives in the Engine's
// sub_transaction ActivitySet and blocks in end_transaction() on the slow link. Cancelling that transaction has to
// cancel the four of them: Activity::cancel() is a simcall, so the very first one resumes the subscriber, whose
// end_sub_transaction() clears the set. Cancelling while iterating the set itself therefore used to leave the
// activities it had not reached yet running, and clear() would then destroy them, orphaning their ActivityImpl in
// the kernel. A single publisher (as in the other cancellation tests of this file) cannot expose this.
TEST_F(DTLCancelTest, CancelStagingTransaction_MultiplePublishers_NoOrphanedActivity)
{
  DO_TEST_WITH_FORK([this]() {
    this->setup_slow_staging_platform();

    for (size_t i = 0; i < 4; i++) {
      sg4::Host::by_name("host-" + std::to_string(i) + ".prod")->add_actor("Pub" + std::to_string(i), [i]() {
        auto dtl    = dtlmod::DTL::connect();
        auto stream = dtl->add_stream("my-output");
        stream->set_engine_type(dtlmod::Engine::Type::Staging);
        stream->set_transport_method(dtlmod::Transport::Method::Mailbox);
        auto var    = stream->define_variable("var", {1000, 1000}, {0, 250 * i}, {1000, 250}, sizeof(double));
        auto engine = stream->open("my-output", dtlmod::Stream::Mode::Publish);

        XBT_INFO("Wait for all publishers to have opened the stream");
        sg4::this_actor::sleep_for(0.5);
        engine->begin_transaction();
        engine->put(var);
        engine->end_transaction();

        // Only T1, in flight, is canceled. The publisher waiting for its transfers in its next begin_transaction()
        // is notified of the cancellation. Which publisher does it is a race, and is not what this test is about, so
        // just let them all carry on with T2.
        try {
          engine->begin_transaction();
        } catch (const dtlmod::TransactionCanceledException&) {
          XBT_INFO("Publisher caught TransactionCanceledException as expected");
          engine->begin_transaction();
        }
        engine->put(var);
        engine->end_transaction();
        engine->close();
        dtlmod::DTL::disconnect();
      });
    }

    sg4::Host::by_name("host-0.cons")->add_actor("SubTestActor", []() {
      auto dtl     = dtlmod::DTL::connect();
      auto stream  = dtl->add_stream("my-output");
      auto engine  = stream->open("my-output", dtlmod::Stream::Mode::Subscribe);
      auto var_sub = stream->inquire_variable("var");

      sg4::Host::by_name("host-1.cons")->add_actor("Canceller", [engine]() {
        sg4::this_actor::sleep_for(1.0);
        XBT_INFO("Cancelling the transaction");
        engine->cancel_transaction(engine->get_current_transaction());
      });

      // No selection: this subscriber gets the whole variable, hence one receive per publisher.
      engine->begin_transaction();
      engine->get(var_sub);
      XBT_INFO("End T1 (will block on the four receives over the slow link)");
      ASSERT_THROW(engine->end_transaction(), dtlmod::TransactionCanceledException);
      XBT_INFO("Subscriber caught TransactionCanceledException as expected");
      XBT_INFO("Carry on with T2");
      engine->begin_transaction();
      engine->get(var_sub);
      engine->end_transaction();
      engine->close();
      dtlmod::DTL::disconnect();
    });

    // SimGrid reports an Activity destroyed while its implementation is still running, which is exactly what an
    // uncancelled leftover produces. Nothing else in this scenario can emit it.
    ::testing::internal::CaptureStderr();
    ASSERT_NO_THROW(sg4::Engine::get_instance()->run());
    std::string output = ::testing::internal::GetCapturedStderr();
    ASSERT_EQ(output.find("freed before its completion"), std::string::npos)
        << "an activity was destroyed without having been canceled:\n"
        << output;
  });
}

// Same defect, other mechanism, on the FileEngine side: cancelling a write fires its on_this_completion_cb, which
// erases it from the very ActivitySet being iterated over, so an indexed loop skipped every other write. Two
// variables are published in the same transaction to get two write activities for the single publisher; with one
// variable (as in CancelFileEngineTransaction_PubMidWrite) the skip cannot show up.
TEST_F(DTLCancelTest, CancelFileEngineTransaction_MultipleWrites_AllCanceled)
{
  DO_TEST_WITH_FORK([this]() {
    this->setup_slow_file_platform();
    auto* wdog_host = sg4::Host::by_name("node-1");

    sg4::Host::by_name("node-0")->add_actor("PubTestActor", [wdog_host]() {
      auto dtl    = dtlmod::DTL::connect();
      auto stream = dtl->add_stream("my-output");
      stream->set_transport_method(dtlmod::Transport::Method::File);
      stream->set_engine_type(dtlmod::Engine::Type::File);
      auto var1   = stream->define_variable("var1", {1000, 1000}, {0, 0}, {1000, 1000}, sizeof(double));
      auto var2   = stream->define_variable("var2", {1000, 1000}, {0, 0}, {1000, 1000}, sizeof(double));
      auto engine = stream->open("cluster:my_fs:/node-0/scratch/my-output", dtlmod::Stream::Mode::Publish);

      wdog_host->add_actor("Canceller", [engine]() {
        sg4::this_actor::sleep_for(1.0);
        XBT_INFO("Cancelling the transaction");
        engine->cancel_transaction(engine->get_current_transaction());
      });

      // T1 starts two slow write activities, one per variable, and returns immediately.
      ASSERT_NO_THROW(engine->begin_transaction());
      ASSERT_NO_THROW(engine->put(var1));
      ASSERT_NO_THROW(engine->put(var2));
      ASSERT_NO_THROW(engine->end_transaction());

      XBT_INFO("Begin T2 (will block waiting for the T1 writes to complete on the slow disk)");
      ASSERT_THROW(engine->begin_transaction(), dtlmod::TransactionCanceledException);
      XBT_INFO("Publisher caught TransactionCanceledException as expected");
      dtlmod::DTL::disconnect();
    });

    // The two writes are the only Io activities of this scenario. Both must end up canceled: a write that the
    // cancellation skipped would instead keep running on the disk and complete normally after the cancellation point.
    int canceled              = 0;
    int finished_after_cancel = 0;
    sg4::Io::on_completion_cb([&canceled, &finished_after_cancel](sg4::Io const& io) {
      if (io.get_state() == sg4::Activity::State::CANCELED)
        canceled++;
      else if (io.get_state() == sg4::Activity::State::FINISHED && sg4::Engine::get_clock() > 1.0)
        finished_after_cancel++;
    });

    ASSERT_NO_THROW(sg4::Engine::get_instance()->run());
    ASSERT_EQ(canceled, 2) << "both pending writes should have been canceled";
    ASSERT_EQ(finished_after_cancel, 0) << "a write survived the cancellation and completed on its own";
  });
}

// The publisher waits in end_transaction() for the put requests of the subscriber (one per Variable), which computes
// for 1s between its begin_transaction() and its get()s. The transaction is canceled at 0.5s, during that wait: the
// publisher must leave end_transaction() with a TransactionCanceledException, and so must the subscriber when it ends
// the transaction, as nothing will be sent anymore. Both then carry on with a second transaction, which must complete
// normally. With two Variables, the publisher is notified twice of the cancellation, but leaves at the first
// notification: the second one is still in its queue when the second transaction starts, and must be discarded.
TEST_F(DTLCancelTest, CancelStagingTransaction_PubWaitingForRequests_Mailbox)
{
  DO_TEST_WITH_FORK([this]() {
    this->setup_slow_staging_platform();
    double pub_canceled_at = -1;
    double sub_canceled_at = -1;
    bool pub_done          = false;
    size_t received        = 0;

    sg4::Host::by_name("host-0.prod")->add_actor("PubTestActor", [&pub_canceled_at, &pub_done]() {
      auto dtl    = dtlmod::DTL::connect();
      auto stream = dtl->add_stream("my-output");
      stream->set_engine_type(dtlmod::Engine::Type::Staging);
      stream->set_transport_method(dtlmod::Transport::Method::Mailbox);
      auto var    = stream->define_variable("var", {100, 100}, {0, 0}, {100, 100}, sizeof(double));
      auto var2   = stream->define_variable("var2", {100, 100}, {0, 0}, {100, 100}, sizeof(double));
      auto engine = stream->open("my-output", dtlmod::Stream::Mode::Publish);

      sg4::Host::by_name("host-1.prod")->add_actor("Canceller", [engine]() {
        sg4::this_actor::sleep_for(0.5);
        XBT_INFO("Cancelling the transaction");
        engine->cancel_transaction(engine->get_current_transaction());
      });

      engine->begin_transaction();
      engine->put(var);
      engine->put(var2);
      try {
        engine->end_transaction();
      } catch (const dtlmod::TransactionCanceledException&) {
        XBT_INFO("Caught TransactionCanceledException while waiting for the put requests, as expected");
        pub_canceled_at = sg4::Engine::get_clock();
      }
      XBT_INFO("Carry on with the next transaction");
      engine->begin_transaction();
      engine->put(var);
      engine->put(var2);
      engine->end_transaction();
      engine->close();
      pub_done = true;
      dtlmod::DTL::disconnect();
    });

    sg4::Host::by_name("host-0.cons")->add_actor("SubTestActor", [&sub_canceled_at, &received]() {
      auto dtl      = dtlmod::DTL::connect();
      auto stream   = dtl->add_stream("my-output");
      auto engine   = stream->open("my-output", dtlmod::Stream::Mode::Subscribe);
      auto var_sub  = stream->inquire_variable("var");
      auto var2_sub = stream->inquire_variable("var2");
      engine->begin_transaction();
      XBT_INFO("Compute for 1s before getting the Variables");
      sg4::this_actor::sleep_for(1);
      engine->get(var_sub);
      engine->get(var2_sub);
      try {
        engine->end_transaction();
      } catch (const dtlmod::TransactionCanceledException&) {
        XBT_INFO("Caught TransactionCanceledException when ending the transaction, as expected");
        sub_canceled_at = sg4::Engine::get_clock();
      }
      XBT_INFO("Carry on with the next transaction");
      engine->begin_transaction();
      engine->get(var_sub);
      engine->get(var2_sub);
      engine->end_transaction();
      received = var_sub->get_local_size() + var2_sub->get_local_size();
      engine->close();
      dtlmod::DTL::disconnect();
    });

    ASSERT_NO_THROW(sg4::Engine::get_instance()->run());
    ASSERT_DOUBLE_EQ(pub_canceled_at, 0.5);
    ASSERT_DOUBLE_EQ(sub_canceled_at, 1.0);
    ASSERT_TRUE(pub_done);
    ASSERT_EQ(received, 2 * 100 * 100 * sizeof(double));
  });
}

// Cancelling a transaction must abort it for every subscriber. Two subscribers get their half of the Variable over the
// slow link (4MB each, 8s in total), and the transaction is canceled at 0.5s while both are in end_transaction(). In
// the Staging engine, one of them (the last to reach the barrier in end_sub_transaction()) waits for the transfers and
// the other waits for it at a second barrier. Both must leave end_transaction() with a TransactionCanceledException,
// and everybody must then be able to close the engine. The outcomes are checked once the simulation is over, as an
// assertion in an actor would not run (and thus not fail) if that actor stayed blocked.
TEST_F(DTLCancelTest, CancelStagingTransaction_MultipleSubscribers_Mailbox)
{
  DO_TEST_WITH_FORK([this]() {
    this->setup_slow_staging_platform();
    bool pub_closed                = false;
    std::array<bool, 2> canceled   = {false, false};
    std::array<bool, 2> sub_closed = {false, false};

    sg4::Host::by_name("host-0.prod")->add_actor("PubTestActor", [&pub_closed]() {
      auto dtl    = dtlmod::DTL::connect();
      auto stream = dtl->add_stream("my-output");
      stream->set_engine_type(dtlmod::Engine::Type::Staging);
      stream->set_transport_method(dtlmod::Transport::Method::Mailbox);
      auto var    = stream->define_variable("var", {1000, 1000}, {0, 0}, {1000, 1000}, sizeof(double));
      auto engine = stream->open("my-output", dtlmod::Stream::Mode::Publish);

      sg4::Host::by_name("host-1.prod")->add_actor("Canceller", [engine]() {
        sg4::this_actor::sleep_for(0.5);
        XBT_INFO("Cancelling the transaction");
        engine->cancel_transaction(engine->get_current_transaction());
      });

      engine->begin_transaction();
      engine->put(var);
      engine->end_transaction();
      engine->close();
      pub_closed = true;
      dtlmod::DTL::disconnect();
    });

    for (size_t i = 0; i < 2; i++)
      sg4::Host::by_name("host-" + std::to_string(i) + ".cons")
          ->add_actor("SubTestActor" + std::to_string(i), [i, &canceled, &sub_closed]() {
            auto dtl     = dtlmod::DTL::connect();
            auto stream  = dtl->add_stream("my-output");
            auto engine  = stream->open("my-output", dtlmod::Stream::Mode::Subscribe);
            auto var_sub = stream->inquire_variable("var");
            var_sub->set_selection({500 * i, 0}, {500, 1000});
            engine->begin_transaction();
            engine->get(var_sub);
            try {
              engine->end_transaction();
            } catch (const dtlmod::TransactionCanceledException&) {
              XBT_INFO("Caught TransactionCanceledException in end_transaction() as expected");
              canceled[i] = true;
            }
            engine->close();
            sub_closed[i] = true;
            dtlmod::DTL::disconnect();
          });

    ASSERT_NO_THROW(sg4::Engine::get_instance()->run());
    ASSERT_TRUE(pub_closed);
    for (size_t i = 0; i < 2; i++) {
      ASSERT_TRUE(canceled[i]) << "subscriber " << i << " did not see the cancellation";
      ASSERT_TRUE(sub_closed[i]) << "subscriber " << i << " did not close the engine";
    }
  });
}

// A transaction canceled before any publisher started it must be skipped by every publisher, each in its own
// begin_transaction(), whatever their arrival order. The four publishers arrive one after the other, after the
// cancellation: each must get a TransactionCanceledException for T1, then all of them carry on with T2, which the
// subscriber must receive as its own T2. The transaction ids are shared by the publishers of the Engine, so the first
// one to skip T1 used to make the others start T2 in place of T1 (and then T3 in place of T2, which nobody would ever
// subscribe to).
TEST_F(DTLCancelTest, CancelStagingTransaction_MultiplePublishers_CanceledBeforeTheyStart_Mailbox)
{
  DO_TEST_WITH_FORK([this]() {
    this->setup_staging_platform();
    std::array<bool, 4> pub_skipped = {false, false, false, false};
    std::array<bool, 4> pub_done    = {false, false, false, false};
    bool sub_skipped                = false;
    size_t received                 = 0;

    for (size_t i = 0; i < 4; i++) {
      sg4::Host::by_name("host-" + std::to_string(i) + ".prod")
          ->add_actor("Pub" + std::to_string(i), [i, &pub_skipped, &pub_done]() {
            auto dtl    = dtlmod::DTL::connect();
            auto stream = dtl->add_stream("my-output");
            stream->set_engine_type(dtlmod::Engine::Type::Staging);
            stream->set_transport_method(dtlmod::Transport::Method::Mailbox);
            auto var    = stream->define_variable("var", {1000, 1000}, {0, 250 * i}, {1000, 250}, sizeof(double));
            auto engine = stream->open("my-output", dtlmod::Stream::Mode::Publish);

            sg4::this_actor::sleep_for(1.0 + 0.1 * i); // arrive after the cancellation, one after the other
            try {
              engine->begin_transaction();
            } catch (const dtlmod::TransactionCanceledException&) {
              XBT_INFO("Caught TransactionCanceledException for T1, as expected");
              pub_skipped[i] = true;
            }
            engine->begin_transaction();
            engine->put(var);
            engine->end_transaction();
            engine->close();
            pub_done[i] = true;
            dtlmod::DTL::disconnect();
          });
    }

    sg4::Host::by_name("host-0.cons")->add_actor("SubTestActor", [&sub_skipped, &received]() {
      auto dtl     = dtlmod::DTL::connect();
      auto stream  = dtl->add_stream("my-output");
      auto engine  = stream->open("my-output", dtlmod::Stream::Mode::Subscribe);
      auto var_sub = stream->inquire_variable("var");

      sg4::Host::by_name("host-1.cons")->add_actor("Canceller", [engine]() {
        sg4::this_actor::sleep_for(0.5);
        XBT_INFO("Cancelling the transaction");
        engine->cancel_transaction(engine->get_current_transaction());
      });

      try {
        engine->begin_transaction(); // waits for the publishers, until the cancellation
      } catch (const dtlmod::TransactionCanceledException&) {
        XBT_INFO("Caught TransactionCanceledException for T1, as expected");
        sub_skipped = true;
      }
      engine->begin_transaction();
      engine->get(var_sub);
      engine->end_transaction();
      received = var_sub->get_local_size();
      engine->close();
      dtlmod::DTL::disconnect();
    });

    ASSERT_NO_THROW(sg4::Engine::get_instance()->run());
    for (size_t i = 0; i < 4; i++) {
      ASSERT_TRUE(pub_skipped[i]) << "publisher " << i << " did not skip the canceled T1";
      ASSERT_TRUE(pub_done[i]) << "publisher " << i << " did not complete T2 and close the engine";
    }
    ASSERT_TRUE(sub_skipped);
    ASSERT_EQ(received, 1000 * 1000 * sizeof(double));
  });
}

// Same on the subscriber side: a transaction canceled before it started must be skipped by every subscriber. The first
// subscriber waits for the publisher when the transaction is canceled, the second one only arrives afterwards, and the
// publisher even later. All of them must skip T1 and then exchange T2.
TEST_F(DTLCancelTest, CancelStagingTransaction_MultipleSubscribers_CanceledBeforeTheyStart_Mailbox)
{
  DO_TEST_WITH_FORK([this]() {
    this->setup_staging_platform();
    bool pub_skipped                = false;
    bool pub_done                   = false;
    std::array<bool, 2> sub_skipped = {false, false};
    std::array<size_t, 2> received  = {0, 0};

    sg4::Host::by_name("host-0.prod")->add_actor("PubTestActor", [&pub_skipped, &pub_done]() {
      auto dtl    = dtlmod::DTL::connect();
      auto stream = dtl->add_stream("my-output");
      stream->set_engine_type(dtlmod::Engine::Type::Staging);
      stream->set_transport_method(dtlmod::Transport::Method::Mailbox);
      auto var    = stream->define_variable("var", {1000, 1000}, {0, 0}, {1000, 1000}, sizeof(double));
      auto engine = stream->open("my-output", dtlmod::Stream::Mode::Publish);

      sg4::Host::by_name("host-1.prod")->add_actor("Canceller", [engine]() {
        sg4::this_actor::sleep_for(0.5);
        XBT_INFO("Cancelling the transaction");
        engine->cancel_transaction(engine->get_current_transaction());
      });

      sg4::this_actor::sleep_for(2.0);
      try {
        engine->begin_transaction();
      } catch (const dtlmod::TransactionCanceledException&) {
        XBT_INFO("Caught TransactionCanceledException for T1, as expected");
        pub_skipped = true;
      }
      engine->begin_transaction();
      engine->put(var);
      engine->end_transaction();
      engine->close();
      pub_done = true;
      dtlmod::DTL::disconnect();
    });

    for (size_t i = 0; i < 2; i++)
      sg4::Host::by_name("host-" + std::to_string(i) + ".cons")
          ->add_actor("SubTestActor" + std::to_string(i), [i, &sub_skipped, &received]() {
            auto dtl     = dtlmod::DTL::connect();
            auto stream  = dtl->add_stream("my-output");
            auto engine  = stream->open("my-output", dtlmod::Stream::Mode::Subscribe);
            auto var_sub = stream->inquire_variable("var");
            var_sub->set_selection({500 * i, 0}, {500, 1000});

            sg4::this_actor::sleep_for(i * 1.0); // the second subscriber arrives after the cancellation
            try {
              engine->begin_transaction();
            } catch (const dtlmod::TransactionCanceledException&) {
              XBT_INFO("Caught TransactionCanceledException for T1, as expected");
              sub_skipped[i] = true;
            }
            engine->begin_transaction();
            engine->get(var_sub);
            engine->end_transaction();
            received[i] = var_sub->get_local_size();
            engine->close();
            dtlmod::DTL::disconnect();
          });

    ASSERT_NO_THROW(sg4::Engine::get_instance()->run());
    ASSERT_TRUE(pub_skipped);
    ASSERT_TRUE(pub_done);
    for (size_t i = 0; i < 2; i++) {
      ASSERT_TRUE(sub_skipped[i]) << "subscriber " << i << " did not skip the canceled T1";
      ASSERT_EQ(received[i], 500 * 1000 * sizeof(double)) << "subscriber " << i << " did not receive T2";
    }
  });
}

// A publisher that skips a canceled transaction while another publisher is already ending it must go through the
// barriers of end_transaction() too: the publishers wait there for each other. The first publisher starts T1 and waits
// in end_transaction() for the second one, which arrives after the cancellation. Both must leave T1 with a
// TransactionCanceledException, then exchange T2 with the subscriber.
TEST_F(DTLCancelTest, CancelStagingTransaction_LatePublisher_OtherOneEnding_Mailbox)
{
  DO_TEST_WITH_FORK([this]() {
    this->setup_staging_platform();
    std::array<bool, 2> pub_canceled = {false, false};
    std::array<bool, 2> pub_done     = {false, false};
    bool sub_canceled                = false;
    size_t received                  = 0;

    for (size_t i = 0; i < 2; i++) {
      sg4::Host::by_name("host-" + std::to_string(i) + ".prod")
          ->add_actor("Pub" + std::to_string(i), [i, &pub_canceled, &pub_done]() {
            auto dtl    = dtlmod::DTL::connect();
            auto stream = dtl->add_stream("my-output");
            stream->set_engine_type(dtlmod::Engine::Type::Staging);
            stream->set_transport_method(dtlmod::Transport::Method::Mailbox);
            auto var    = stream->define_variable("var", {1000, 1000}, {0, 500 * i}, {1000, 500}, sizeof(double));
            auto engine = stream->open("my-output", dtlmod::Stream::Mode::Publish);

            sg4::this_actor::sleep_for(i * 1.0); // the second publisher arrives after the cancellation
            try {
              engine->begin_transaction();
              engine->put(var);
              engine->end_transaction(); // the first publisher waits here for the second one
            } catch (const dtlmod::TransactionCanceledException&) {
              XBT_INFO("Caught TransactionCanceledException for T1, as expected");
              pub_canceled[i] = true;
            }
            engine->begin_transaction();
            engine->put(var);
            engine->end_transaction();
            engine->close();
            pub_done[i] = true;
            dtlmod::DTL::disconnect();
          });
    }

    sg4::Host::by_name("host-0.cons")->add_actor("SubTestActor", [&sub_canceled, &received]() {
      auto dtl     = dtlmod::DTL::connect();
      auto stream  = dtl->add_stream("my-output");
      auto engine  = stream->open("my-output", dtlmod::Stream::Mode::Subscribe);
      auto var_sub = stream->inquire_variable("var");

      sg4::Host::by_name("host-1.cons")->add_actor("Canceller", [engine]() {
        sg4::this_actor::sleep_for(0.5);
        XBT_INFO("Cancelling the transaction");
        engine->cancel_transaction(engine->get_current_transaction());
      });

      try {
        engine->begin_transaction();
        engine->get(var_sub);
        engine->end_transaction();
      } catch (const dtlmod::TransactionCanceledException&) {
        XBT_INFO("Caught TransactionCanceledException for T1, as expected");
        sub_canceled = true;
      }
      engine->begin_transaction();
      engine->get(var_sub);
      engine->end_transaction();
      received = var_sub->get_local_size();
      engine->close();
      dtlmod::DTL::disconnect();
    });

    ASSERT_NO_THROW(sg4::Engine::get_instance()->run());
    for (size_t i = 0; i < 2; i++) {
      ASSERT_TRUE(pub_canceled[i]) << "publisher " << i << " did not see the cancellation of T1";
      ASSERT_TRUE(pub_done[i]) << "publisher " << i << " did not complete T2 and close the engine";
    }
    ASSERT_TRUE(sub_canceled);
    ASSERT_EQ(received, 1000 * 1000 * sizeof(double));
  });
}

// Same as CancelStagingTransaction_MultiplePublishers_CanceledBeforeTheyStart_Mailbox with a File Engine: the two
// publishers arrive after the cancellation of T1, must each skip it, and then exchange T2 with the subscriber. A
// canceled transaction used to stay the next one of every publisher, which could then never start any other one.
TEST_F(DTLCancelTest, CancelFileEngineTransaction_MultiplePublishers_CanceledBeforeTheyStart)
{
  DO_TEST_WITH_FORK([this]() {
    this->setup_file_platform();
    std::array<bool, 2> pub_skipped = {false, false};
    std::array<bool, 2> pub_done    = {false, false};
    bool sub_skipped                = false;
    size_t received                 = 0;

    for (size_t i = 0; i < 2; i++) {
      sg4::Host::by_name("node-" + std::to_string(i))
          ->add_actor("Pub" + std::to_string(i), [i, &pub_skipped, &pub_done]() {
            auto dtl    = dtlmod::DTL::connect();
            auto stream = dtl->add_stream("my-output");
            stream->set_transport_method(dtlmod::Transport::Method::File);
            stream->set_engine_type(dtlmod::Engine::Type::File);
            auto var    = stream->define_variable("var", {1000, 1000}, {0, 500 * i}, {1000, 500}, sizeof(double));
            auto engine = stream->open("cluster:my_fs:/pfs/my-output", dtlmod::Stream::Mode::Publish);

            sg4::this_actor::sleep_for(1.0 + 0.1 * i); // arrive after the cancellation, one after the other
            try {
              engine->begin_transaction();
            } catch (const dtlmod::TransactionCanceledException&) {
              XBT_INFO("Caught TransactionCanceledException for T1, as expected");
              pub_skipped[i] = true;
            }
            engine->begin_transaction();
            engine->put(var);
            engine->end_transaction();
            engine->close();
            pub_done[i] = true;
            dtlmod::DTL::disconnect();
          });
    }

    sg4::Host::by_name("node-2")->add_actor("SubTestActor", [&sub_skipped, &received]() {
      auto dtl     = dtlmod::DTL::connect();
      auto stream  = dtl->add_stream("my-output");
      auto engine  = stream->open("cluster:my_fs:/pfs/my-output", dtlmod::Stream::Mode::Subscribe);
      auto var_sub = stream->inquire_variable("var");

      sg4::Host::by_name("node-3")->add_actor("Canceller", [engine]() {
        sg4::this_actor::sleep_for(0.5);
        XBT_INFO("Cancelling the transaction");
        engine->cancel_transaction(engine->get_current_transaction());
      });

      try {
        engine->begin_transaction(); // waits for the publishers, until the cancellation
      } catch (const dtlmod::TransactionCanceledException&) {
        XBT_INFO("Caught TransactionCanceledException for T1, as expected");
        sub_skipped = true;
      }
      engine->begin_transaction();
      engine->get(var_sub);
      engine->end_transaction();
      received = var_sub->get_local_size();
      engine->close();
      dtlmod::DTL::disconnect();
    });

    ASSERT_NO_THROW(sg4::Engine::get_instance()->run());
    for (size_t i = 0; i < 2; i++) {
      ASSERT_TRUE(pub_skipped[i]) << "publisher " << i << " did not skip the canceled T1";
      ASSERT_TRUE(pub_done[i]) << "publisher " << i << " did not complete T2 and close the engine";
    }
    ASSERT_TRUE(sub_skipped);
    ASSERT_EQ(received, 1000 * 1000 * sizeof(double));
  });
}
