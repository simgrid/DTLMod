/* Copyright (c) 2022-2026. The SWAT Team. All rights reserved.          */

/* This program is free software; you can redistribute it and/or modify it
 * under the terms of the license (GNU LGPL) which comes with this package. */

#ifndef __DTLMOD_ENGINE_HPP__
#define __DTLMOD_ENGINE_HPP__

#include <simgrid/s4u/ActivitySet.hpp>
#include <simgrid/s4u/Actor.hpp>
#include <simgrid/s4u/Barrier.hpp>
#include <simgrid/s4u/Comm.hpp>
#include <simgrid/s4u/ConditionVariable.hpp>
#include <simgrid/s4u/Host.hpp>
#include <simgrid/s4u/Mutex.hpp>
#include <xbt/asserts.h>
#include <xbt/log.h>

#include <atomic>
#include <set>
#include <string>

#include "dtlmod/ActorRegistry.hpp"
#include "dtlmod/Transport.hpp"
#include "dtlmod/Variable.hpp"

namespace sg4  = simgrid::s4u;
namespace sgfs = simgrid::fsmod;

namespace dtlmod {

class Stream;

/// @brief A class that interface the Stream defined by users and the Transport methods that actually handle data
///        movement and storage.
class Engine {
public:
  /// @brief An enum that defines the type of Engine supported by the DTL
  enum class Type {
    /// @brief The Engine Type has not been specified yet.
    Undefined,
    /// @brief File Engine. Relies on files written to and read from a file system to transport data from publisher(s)
    /// to subscriber(s).
    File,
    /// @brief Staging Engine. Relies on communications to to transport data from publisher(s) to subscriber(s).
    Staging
  };

  friend class Stream;
  friend class StagingTransport;
  friend class StagingMboxTransport;
  friend class StagingMqTransport;

private:
  std::string name_;
  Type type_                            = Type::Undefined;
  std::shared_ptr<Transport> transport_ = nullptr;
  std::weak_ptr<Stream> stream_;
  bool simulate_memory_copy_ = false;

  bool pub_ever_present_ = false;
  // A canceled transaction stays canceled: an actor that only reaches it later must still skip it, even if other
  // transactions were canceled in the meantime.
  std::set<unsigned int> canceled_transactions_;
  std::atomic<bool> pub_stream_ended_{false};

  ActorRegistry publishers_;

  ActorRegistry subscribers_;

  sg4::ActivitySet pub_transaction_;
  sg4::ActivitySet sub_transaction_;

  // Private methods for Stream (friend)
  void add_publisher(sg4::ActorPtr actor);
  void add_subscriber(sg4::ActorPtr actor);

protected:
  // Accessors for Transport classes (friend) and Python bindings
  [[nodiscard]] const sg4::ActivitySet& get_pub_transaction() const noexcept { return pub_transaction_; }
  [[nodiscard]] sg4::ActivitySet& get_pub_transaction() noexcept { return pub_transaction_; }
  [[nodiscard]] const sg4::ActivitySet& get_sub_transaction() const noexcept { return sub_transaction_; }
  [[nodiscard]] sg4::ActivitySet& get_sub_transaction() noexcept { return sub_transaction_; }

  // Protected virtual methods for derived classes to implement
  [[nodiscard]] virtual unsigned int get_current_transaction_impl() const noexcept     = 0;
  [[nodiscard]] virtual unsigned int get_current_sub_transaction_impl() const noexcept = 0;
  // The transaction that cancel_transaction(transaction_id) actually cancels, which an Engine may adjust
  [[nodiscard]] virtual unsigned int get_transaction_to_cancel(unsigned int transaction_id) const
  {
    return transaction_id;
  }

  // Protected methods for derived classes only

  /// Cancel every activity of that set that is still in flight.
  ///
  /// The set is snapshot before anything is cancelled, because Activity::cancel() mutates it in two different ways:
  /// it is a simcall, hence a scheduling point at which a resumed actor can clear the set, and it fires the
  /// on_this_completion callbacks, one of which erases the activity from the set it belongs to. Iterating the set
  /// itself would thus skip activities and, worse, let them be destroyed before being cancelled. Activities that are
  /// already over are left alone, so that their completion callbacks are not fired a second time.
  static void cancel_pending_activities(sg4::ActivitySet& activities);
  /// Cancel whatever is still in flight in that set, then empty it. Dropping the references to a running activity
  /// would leave its ActivityImpl alive in the kernel, still consuming resources, with no handle left to wait on it.
  static void drain(sg4::ActivitySet& activities);

  void close_stream() const;
  [[nodiscard]] std::shared_ptr<Stream> get_stream() const { return stream_.lock(); }
  void set_transport(std::shared_ptr<Transport> transport) noexcept { transport_ = transport; }
  [[nodiscard]] const std::shared_ptr<Transport>& get_transport() const noexcept { return transport_; }

  [[nodiscard]] ActorRegistry& get_publishers() noexcept { return publishers_; }
  [[nodiscard]] const ActorRegistry& get_publishers() const noexcept { return publishers_; }
  [[nodiscard]] ActorRegistry& get_subscribers() noexcept { return subscribers_; }
  [[nodiscard]] const ActorRegistry& get_subscribers() const noexcept { return subscribers_; }

  [[nodiscard]] bool pub_ever_present() const noexcept { return pub_ever_present_; }

  // Whether this Engine should simulate the cost of a local memory copy before a put, as set on its Stream at the
  // time this Engine was created.
  [[nodiscard]] bool should_simulate_memory_copy() const noexcept { return simulate_memory_copy_; }
  // Simulate the cost of a local memory copy as a loopback network transfer on the calling actor's host.
  void simulate_memory_copy_overhead(size_t bytes) const;

  [[nodiscard]] bool is_canceled() const noexcept { return not canceled_transactions_.empty(); }
  [[nodiscard]] bool is_transaction_canceled(unsigned int tx_id) const noexcept
  {
    return canceled_transactions_.find(tx_id) != canceled_transactions_.end();
  }

  // Set once the last publisher has closed the engine: no further transaction will ever be produced, so a subscriber
  // waiting for one that was never produced must be released with an EndOfStreamException rather than block forever.
  void mark_pub_stream_ended() noexcept { pub_stream_ended_ = true; }
  [[nodiscard]] bool pub_stream_ended() const noexcept { return pub_stream_ended_; }

  // Pure virtual methods for derived classes to implement
  virtual void create_transport(const Transport::Method& transport_method) = 0;
  virtual void begin_pub_transaction() = 0;
  virtual void end_pub_transaction()   = 0;
  virtual void pub_close()                                                 = 0;
  virtual void begin_sub_transaction() = 0;
  virtual void end_sub_transaction()   = 0;
  virtual void sub_close()             = 0;
  virtual void cancel_activities()                                         = 0;

public:
  /// \cond EXCLUDE_FROM_DOCUMENTATION
  explicit Engine(const std::string& name, std::shared_ptr<Stream> stream, Type type);
  virtual ~Engine() = default;
  /// \endcond

  /// @brief Helper function to print out the name of the Engine.
  /// @return the corresponding string
  [[nodiscard]] const std::string& get_name() const noexcept { return name_; }
  /// @brief Helper function to print out the name of the Engine.
  /// @return the corresponding C-string
  [[nodiscard]] const char* get_cname() const noexcept { return name_.c_str(); }

  /// @brief Start a transaction on an Engine.
  /// @throws EndOfStreamException on the subscriber side, if all the publishers have closed the Engine and the
  ///         requested transaction will thus never be produced. This includes publishers that closed the Engine
  ///         without ever starting a transaction.
  /// @throws TransactionCanceledException if the transaction has been canceled with cancel_transaction().
  void begin_transaction();

  /// @brief Put a Variable in the DTL using a specific Engine. If the Stream this Engine belongs to was configured
  ///        with Stream::set_simulate_memory_copy(true), a local memory copy overhead is simulated first.
  /// @param var The variable to put in the DTL
  /// @note The simulated memory copy is not part of the transaction: cancel_transaction() does not interrupt it.
  void put(const std::shared_ptr<Variable>& var) const;

  /// @brief Put a Variable in the DTL using a specific Engine. If the Stream this Engine belongs to was configured
  ///        with Stream::set_simulate_memory_copy(true), a local memory copy overhead is simulated first.
  /// @param var The variable to put in the DTL
  /// @param simulated_size_in_bytes The simulated size of the Variable (can be different of actual size)
  void put(const std::shared_ptr<Variable>& var, size_t simulated_size_in_bytes) const;

  /// @brief Get a Variable from the DTL
  /// @param var The Variable to get in the DTL (Have to do an Inquire first).
  void get(const std::shared_ptr<Variable>& var) const;

  /// @brief End a transaction on an Engine.
  /// @throws TransactionCanceledException if the transaction has been canceled with cancel_transaction(), on the
  ///         subscriber side, and also on the publisher side with a Staging Engine. The transaction is then aborted for
  ///         this actor, which can start the next one with begin_transaction().
  void end_transaction();

  /// @brief Get the id of the current transaction (on the Publish side).
  /// @return The id of the ongoing transaction.
  [[nodiscard]] unsigned int get_current_transaction() const noexcept { return get_current_transaction_impl(); }

  /// @brief Cancel all in-flight activities of a specific transaction, unblocking publishers and subscribers.
  /// @param transaction_id The id of the transaction to cancel. If both sides have already moved past this
  ///        transaction, the call is a no-op to avoid accidentally cancelling a subsequent transaction.
  /// @note Must be called from an external actor not participating in the transaction.
  /// @note With a Staging Engine, publishers start their next transaction (see get_current_transaction()) before the
  ///       data of the previous one is fully transferred. Canceling the next transaction in the meantime cancels the
  ///       previous one, still in flight, instead.
  /// @note A local memory copy simulated before a put (see Stream::set_simulate_memory_copy()) is not interrupted:
  ///       the publisher only notices the cancellation once this copy is over.
  void cancel_transaction(unsigned int transaction_id);

  /// @brief Close the Engine associated to a Stream.
  /// @note Publishers synchronize when closing the Engine: this call blocks until every publisher has called close(),
  ///       whether or not they started a transaction. Subscribers do the same once they have started a transaction.
  ///       Once the last publisher has closed the Engine, subscribers waiting for a transaction that was never
  ///       produced are released with an EndOfStreamException.
  void close();
};

} // namespace dtlmod
#endif
