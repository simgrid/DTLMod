/* Copyright (c) 2022-2026. The SWAT Team. All rights reserved.          */

/* This program is free software; you can redistribute it and/or modify it
 * under the terms of the license (GNU LGPL) which comes with this package. */

#include <boost/algorithm/string.hpp>
#include <boost/algorithm/string/split.hpp>

#include <fsmod/FileSystem.hpp>
#include <fsmod/PathUtil.hpp>

#include <simgrid/Exception.hpp>
#include <simgrid/s4u/Actor.hpp>
#include <simgrid/s4u/Engine.hpp>
#include <simgrid/s4u/MessageQueue.hpp>

#include <algorithm>

#include "dtlmod/DTL.hpp"
#include "dtlmod/DTLException.hpp"
#include "dtlmod/FileEngine.hpp"

XBT_LOG_NEW_DEFAULT_SUBCATEGORY(dtlmod_file_engine, dtlmod_engine, "DTL logging about file-based Engines");

namespace dtlmod {
/// \cond EXCLUDE_FROM_DOCUMENTATION

void FileEngine::cancel_activities()
{
  // Cancelling a write activity fires its on_this_completion_cb, which erases it from the set being cancelled. Going
  // through cancel_pending_activities() rather than indexing the sets directly is what keeps that from skipping every
  // other activity.
  for (auto& [actor, aset] : file_pub_transaction_)
    cancel_pending_activities(aset);
  for (auto& [actor, aset] : file_sub_transaction_)
    cancel_pending_activities(aset);
  pub_transaction_completed_->notify_all();
  pub_activities_completed_->notify_all();
}

// FileEngines require to know where to (virtually) write file. This information is given by fullpath which has the
// following format: NetZone:FileSystem:PathToDirectory
FileEngine::FileEngine(std::string_view fullpath, const std::shared_ptr<Stream>& stream)
    : Engine(std::string(fullpath), stream, Engine::Type::File)
{
  XBT_DEBUG("Create a new FileEngine writing in %s", std::string(fullpath).c_str());

  // Parse fullpath
  std::vector<std::string> tokens;
  boost::split(tokens, std::string(fullpath), boost::is_any_of(":"), boost::token_compress_on);
  if (tokens.size() != 3)
    throw IncorrectPathDefinitionException(XBT_THROW_POINT, std::string(fullpath));

  // Get the NetZone first
  netzone_ = sg4::Engine::get_instance()->netzone_by_name_or_null(tokens[0]);
  if (!netzone_)
    throw IncorrectPathDefinitionException(XBT_THROW_POINT, "Unknown NetZone named: " + tokens[0]);

  // Get the file system in this NetZone. If no file system with the given name exists, the .at() raises an exception
  try {
    file_system_ = sgfs::FileSystem::get_file_systems_by_netzone(netzone_).at(tokens[1]);
  } catch (const std::out_of_range&) {
    throw IncorrectPathDefinitionException(XBT_THROW_POINT, "Unknown File System named: " + tokens[1]);
  }
  // Extract the partition from the PathToDirectory
  partition_ = file_system_->get_partition_for_path_or_null(tokens[2]);
  if (!partition_)
    throw IncorrectPathDefinitionException(XBT_THROW_POINT, "Cannot find a partition for that name: " + tokens[2]);

  // Parse the path within the partition for debug purposes
  auto simplified_path                   = sgfs::PathUtil::simplify_path_string(tokens[2]);
  auto path_at_mp                        = sgfs::PathUtil::path_at_mount_point(simplified_path, partition_->get_name());
  std::tie(working_directory_, dataset_) = sgfs::PathUtil::split_path(path_at_mp);
  XBT_DEBUG("Partition: %s; Working Directory : %s; Data Set: %s", partition_->get_cname(), working_directory_.c_str(),
            dataset_.c_str());

  // If this directory doesn't exist yet, create it
  if (!file_system_->directory_exists(tokens[2])) {
    XBT_DEBUG("Creating Directory '%s' on '%s' partition", path_at_mp.c_str(), partition_->get_cname());
    file_system_->create_directory(tokens[2]);
  }
}

void FileEngine::create_transport(const Transport::Method& /*transport_method*/)
{
  // This function is called in a critical section. Transport can only be created once.
  set_transport(std::make_shared<FileTransport>(this));
}

std::shared_ptr<FileTransport> FileEngine::get_file_transport() const
{
  auto transport = std::dynamic_pointer_cast<FileTransport>(get_transport());
  if (!transport)                                                                                // LCOV_EXCL_LINE
    throw TransportEngineMismatchException(XBT_THROW_POINT, "Transport is not a FileTransport"); // LCOV_EXCL_LINE
  return transport;
} // LCOV_EXCL_LINE

std::string FileEngine::get_path_to_dataset() const
{
  return partition_->get_name() + working_directory_ + "/" + dataset_ + "/";
}

void FileEngine::begin_pub_transaction()
{
  auto self                         = sg4::Actor::self();
  const unsigned int transaction_id = pub_last_transaction_[self] + 1;

  // The next transaction of this publisher was canceled before it started it: skip it, so that its next call starts
  // the following one. Each publisher skips it on its own.
  if (is_transaction_canceled(transaction_id)) {
    pub_last_transaction_[self] = transaction_id;
    current_pub_transaction_id_ = std::max(current_pub_transaction_id_, transaction_id);
    XBT_DEBUG("Publish Transaction %u canceled before %s started it: skip it", transaction_id, self->get_cname());
    // Other publishers already ending this transaction wait for this one at the barrier of end_pub_transaction(). The
    // last one there marks the transaction as over.
    if (pub_ending_transaction_id_ == transaction_id && get_publishers().is_last_at_barrier())
      pub_transaction_in_progress_ = false;
    throw TransactionCanceledException(XBT_THROW_POINT);
  }

  if (!pub_transaction_in_progress_) {
    pub_transaction_in_progress_ = true;
    current_pub_transaction_id_  = transaction_id;
    XBT_DEBUG("Publish Transaction %u started by %s", current_pub_transaction_id_, sg4::Actor::self()->get_cname());
  }

  if (current_pub_transaction_id_ > 1) { // This is not the first transaction.
    // Wait for the completion of the Publish activities from the previous transaction
    XBT_DEBUG("Wait for the completion of %u publish activities from the previous transaction",
              file_pub_transaction_[self].size());
    while (!is_canceled() && file_pub_transaction_[self].size() > 0) {
      std::unique_lock lock(*(get_publishers().get_mutex()));
      pub_activities_completed_->wait(lock);
    }
    if (is_transaction_canceled(current_pub_transaction_id_)) {
      pub_last_transaction_[self] = current_pub_transaction_id_;
      throw TransactionCanceledException(XBT_THROW_POINT);
    }
    XBT_DEBUG("All on-flight publish activities are completed. Proceed with the current transaction.");
    get_file_transport()->clear_to_write_in_transaction(self);
  }
}

void FileEngine::end_pub_transaction()
{
  auto self                   = sg4::Actor::self();
  auto transport              = get_file_transport();
  pub_ending_transaction_id_  = std::max(pub_ending_transaction_id_, current_pub_transaction_id_);
  pub_last_transaction_[self] = current_pub_transaction_id_;

  // This is the end of the first transaction, create a barrier
  if (auto pub_barrier = get_publishers().get_or_create_barrier())
    XBT_DEBUG("Barrier created for %zu publishers", get_publishers().count());

  // Publisher gets the list of files and size to write that has been build during the put() operations
  auto to_write = transport->get_to_write_in_transaction_by_actor(self);

  // Start the write activities for that transaction
  XBT_DEBUG("Start the %d publish activities for the transaction", file_pub_transaction_[self].size());
  for (const auto& [file, size] : to_write) {
    auto write = file->write_async(size, true);
    write->on_this_completion_cb([this, self, write, size](sg4::Io const&) {
      XBT_DEBUG("%llu bytes have been written for Actor %s", size, self->get_cname());
      pub_activities_completed_->notify_all();
      file_pub_transaction_[self].erase(write);
    });
    file_pub_transaction_[self].push(write);
  }

  if (get_publishers().is_last_at_barrier()) {
    // Mark this transaction as over
    pub_transaction_in_progress_ = false;
    // A new pub transaction has been completed, notify subscribers
    // Transactions canceled before they started were never completed: the ids may jump
    completed_pub_transaction_id_ = current_pub_transaction_id_;
    XBT_DEBUG("Notify subscribers that transaction %u is over", completed_pub_transaction_id_);
    pub_transaction_completed_->notify_all();
  }
}

void FileEngine::pub_close()
{
  auto self      = sg4::Actor::self();
  auto transport = get_file_transport();

  XBT_DEBUG("Publisher '%s' is closing the engine '%s'", self->get_cname(), get_cname());
  // A publisher may close without having ever ended a transaction, in which case the barrier used below to detect the
  // last publisher to close does not exist yet. Create it now, while all the publishers are still registered.
  if (auto pub_barrier = get_publishers().get_or_create_barrier())
    XBT_DEBUG("Barrier created for %zu publishers", get_publishers().count());

  XBT_DEBUG("[%s] Wait for the completion of %u publish activities from the previous transaction", get_cname(),
            file_pub_transaction_[self].size());
  while (!is_transaction_canceled(current_pub_transaction_id_) && file_pub_transaction_[self].size() > 0) {
    std::unique_lock lock(*(get_publishers().get_mutex()));
    pub_activities_completed_->wait(lock);
  }
  transport->clear_to_write_in_transaction(self);

  get_publishers().remove(self);

  // Synchronize Publishers on engine closing
  if (get_publishers().is_last_at_barrier()) {
    XBT_DEBUG("[%s] last publish transaction is over", get_cname());
    XBT_DEBUG("All publishers have called the Engine::close() function");
    close_stream();
    XBT_DEBUG("Closing opened files");
    transport->close_pub_files();
    XBT_DEBUG("Engine '%s' is now closed for all publishers ", get_cname());
    get_stream()->export_metadata_to_file();
    // No more transactions will ever be produced: release any subscriber blocked waiting for one.
    mark_pub_stream_ended();
    pub_transaction_completed_->notify_all();
  }
}

void FileEngine::begin_sub_transaction()
{
  auto self                         = sg4::Actor::self();
  const unsigned int transaction_id = sub_last_transaction_[self] + 1;

  // The next transaction of this subscriber was canceled before it started it: skip it, as publishers do
  if (is_transaction_canceled(transaction_id)) {
    sub_last_transaction_[self] = transaction_id;
    current_sub_transaction_id_ = std::max(current_sub_transaction_id_, transaction_id);
    XBT_DEBUG("Subscribe Transaction %u canceled before %s started it: skip it", transaction_id, self->get_cname());
    throw TransactionCanceledException(XBT_THROW_POINT);
  }

  // Only one subscriber has to do this
  if (!sub_transaction_in_progress_) {
    sub_transaction_in_progress_ = true;
    current_sub_transaction_id_  = transaction_id;
    XBT_DEBUG("Subscribe Transaction %u started by %s", current_sub_transaction_id_, sg4::Actor::self()->get_cname());
  }

  // We have publishers on that stream, wait for them to complete a transaction first
  if (not get_publishers().is_empty()) {
    std::unique_lock lock(*get_subscribers().get_mutex());
    while (!is_transaction_canceled(current_sub_transaction_id_) &&
           completed_pub_transaction_id_ < current_sub_transaction_id_ && !pub_stream_ended()) {
      XBT_DEBUG("Wait for publishers to end the transaction I need");
      pub_transaction_completed_->wait(lock);
    }
    if (is_transaction_canceled(current_sub_transaction_id_)) {
      sub_transaction_in_progress_ = false;
      sub_last_transaction_[self]  = current_sub_transaction_id_;
      throw TransactionCanceledException(XBT_THROW_POINT);
    }
    if (completed_pub_transaction_id_ < current_sub_transaction_id_ && pub_stream_ended()) {
      sub_transaction_in_progress_ = false;
      sub_last_transaction_[self]  = current_sub_transaction_id_;
      throw EndOfStreamException(XBT_THROW_POINT);
    }
    XBT_DEBUG("Publishers stored metadata for that transaction, proceed");
  } else if (pub_stream_ended() && completed_pub_transaction_id_ < current_sub_transaction_id_) {
    // All publishers have already closed (so the wait above is skipped) and the transaction we want was never
    // produced. Without this the subscriber would fall through and read data that does not exist.
    sub_transaction_in_progress_ = false;
    sub_last_transaction_[self]  = current_sub_transaction_id_;
    throw EndOfStreamException(XBT_THROW_POINT);
  }
}

void FileEngine::end_sub_transaction()
{
  auto self                   = sg4::Actor::self();
  auto transport              = get_file_transport();
  sub_last_transaction_[self] = current_sub_transaction_id_;

  // The files subscribers need to read may not have been fully written. Wait to be notified completion of the publish
  // activities
  if (!is_transaction_canceled(current_sub_transaction_id_) &&
      current_sub_transaction_id_ == current_pub_transaction_id_ && not get_publishers().is_empty()) {
    XBT_DEBUG("Wait for the completion of publish activities from the current transaction");
    pub_activities_completed_->wait(std::unique_lock(*get_subscribers().get_mutex()));
    XBT_DEBUG("All on-flight publish activities are completed. Proceed with the subscribe activities.");
  }
  if (is_transaction_canceled(current_sub_transaction_id_)) {
    transport->close_sub_files(self);
    transport->clear_to_read_in_transaction(self);
    sub_transaction_in_progress_ = false;
    throw TransactionCanceledException(XBT_THROW_POINT);
  }

  // Subscriber get the list of files and size to read that has been build during the get() operations
  auto to_read = transport->get_to_read_in_transaction_by_actor(self);

  // Start the read activities for that transaction
  for (const auto& [file, size] : to_read)
    file_sub_transaction_[self].push(file->read_async(size));

  XBT_DEBUG("Wait for the %d subscribe activities for the transaction", file_sub_transaction_[self].size());
  try {
    file_sub_transaction_[self].wait_all();
  } catch (const simgrid::CancelException&) {
    // The reads can only be canceled through cancel_transaction()
    if (!is_canceled())
      throw; // LCOV_EXCL_LINE
    drain(file_sub_transaction_[self]);
    transport->close_sub_files(self);
    transport->clear_to_read_in_transaction(self);
    sub_transaction_in_progress_ = false;
    throw TransactionCanceledException(XBT_THROW_POINT);
  }
  if (is_transaction_canceled(current_sub_transaction_id_)) {
    drain(file_sub_transaction_[self]);
    transport->close_sub_files(self);
    transport->clear_to_read_in_transaction(self);
    sub_transaction_in_progress_ = false;
    throw TransactionCanceledException(XBT_THROW_POINT);
  }
  file_sub_transaction_[self].clear();
  // Close files opened in this transaction
  transport->close_sub_files(self);
  // Clear the vector of things to read
  transport->clear_to_read_in_transaction(self);

  XBT_DEBUG("All on-flight subscribe activities are completed.");

  // This is the end of the first transaction, create a barrier
  if (auto sub_barrier = get_subscribers().get_or_create_barrier())
    XBT_DEBUG("Barrier created for %zu subscribers", get_subscribers().count());

  // Evict this transaction's metadata once all subscribers have completed their reads.
  // Only applies in the concurrent streaming scenario (pub was registered on this same engine).
  if (pub_ever_present()) {
    unsigned int tx_to_evict = 0;
    {
      std::unique_lock lock(*get_subscribers().get_mutex());
      if (++subs_completed_current_tx_ == get_subscribers().count()) {
        subs_completed_current_tx_ = 0;
        tx_to_evict                = current_sub_transaction_id_;
      }
    }
    if (tx_to_evict > 0)
      if (auto s = get_stream())
        s->flush_and_evict_transaction(tx_to_evict);
  }

  // Mark this transaction as over
  sub_transaction_in_progress_ = false;
}

void FileEngine::sub_close()
{
  auto self = sg4::Actor::self();
  XBT_DEBUG("Subscriber '%s' is closing the engine", self->get_cname());

  get_subscribers().remove(self);
  // Synchronize subscribers on engine closing
  if (get_subscribers().is_last_at_barrier()) {
    XBT_DEBUG("All subscribers have called the Engine::close() function");
    close_stream();
    XBT_DEBUG("Engine '%s' is now closed for all subscribers ", get_cname());
  }
}

/// \endcond
} // namespace dtlmod
