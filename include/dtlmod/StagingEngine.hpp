/* Copyright (c) 2023-2026. The SWAT Team. All rights reserved.          */

/* This program is free software; you can redistribute it and/or modify it
 * under the terms of the license (GNU LGPL) which comes with this package. */

#ifndef __DTLMOD_ENGINE_STAGING_HPP__
#define __DTLMOD_ENGINE_STAGING_HPP__

#include <atomic>
#include <map>
#include <set>

#include "dtlmod/Engine.hpp"

XBT_LOG_EXTERNAL_CATEGORY(dtlmod);

namespace dtlmod {
class StagingTransport;

/// \cond EXCLUDE_FROM_DOCUMENTATION
class StagingEngine : public Engine {
  friend class Stream;

  sg4::ConditionVariablePtr first_pub_transaction_started_ = sg4::ConditionVariable::create();
  sg4::ConditionVariablePtr sub_transaction_started_       = sg4::ConditionVariable::create();
  std::atomic<unsigned int> num_subscribers_starting_{0};
  bool pub_closing_                                        = false;
  bool sub_closing_                                        = false;
  unsigned int current_pub_transaction_id_                 = 0;
  unsigned int completed_pub_transaction_id_               = 0;
  bool pub_transaction_in_progress_                        = false;
  sg4::ConditionVariablePtr pub_transaction_completed_     = sg4::ConditionVariable::create();

  unsigned int current_sub_transaction_id_ = 0;
  bool sub_transaction_in_progress_        = false;
  // Subscribers that created their rendez-vous points with the publishers, at their first transaction
  std::set<sg4::ActorPtr> subscribers_with_rendez_vous_points_;

  // The transaction ids above are shared by all the publishers (resp. subscribers) of the Engine. Each actor also keeps
  // track of the last transaction it went through (completed, aborted, or skipped because it was canceled before the
  // actor started it), so that every actor skips a canceled transaction on its own, whatever its arrival order.
  std::map<sg4::ActorPtr, unsigned int> pub_last_transaction_;
  std::map<sg4::ActorPtr, unsigned int> sub_last_transaction_;
  // The last transaction some publisher (resp. subscriber) entered end_transaction() for. Those actors wait for the
  // others at the barriers there, so an actor that skips this very transaction must go through these barriers too.
  // Nobody can be ending a later one: no actor gets past these barriers before all the others reached them.
  unsigned int pub_ending_transaction_id_ = 0;
  unsigned int sub_ending_transaction_id_ = 0;

  void create_transport(const Transport::Method& transport_method) override;
  void begin_pub_transaction() override;
  void end_pub_transaction() override;
  void pub_close() override;
  [[noreturn]] void skip_canceled_pub_transaction(unsigned int transaction_id);
  [[noreturn]] void skip_canceled_sub_transaction(unsigned int transaction_id);
  void begin_sub_transaction() override;
  [[nodiscard]] bool await_first_pub_transaction(unsigned int transaction_id);
  void await_completed_pub_transaction();
  void end_sub_transaction() override;
  void sub_close() override;
  void cancel_activities() override;
  [[nodiscard]] unsigned int get_transaction_to_cancel(unsigned int transaction_id) const override;
  [[nodiscard]] unsigned int get_current_transaction_impl() const noexcept override
  {
    return current_pub_transaction_id_;
  }
  [[nodiscard]] unsigned int get_current_sub_transaction_impl() const noexcept override
  {
    return current_sub_transaction_id_;
  }

protected:
  [[nodiscard]] std::shared_ptr<StagingTransport> get_staging_transport() const;

public:
  explicit StagingEngine(std::string_view name, const std::shared_ptr<Stream>& stream)
      : Engine(std::string(name), stream, Engine::Type::Staging)
  {
  }
};
/// \endcond

} // namespace dtlmod
#endif
