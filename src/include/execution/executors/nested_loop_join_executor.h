//===----------------------------------------------------------------------===//
//
//                         BusTub
//
// nested_loop_join_executor.h
//
// Identification: src/include/execution/executors/nested_loop_join_executor.h
//
// Copyright (c) 2015-2025, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//

#pragma once

#include <memory>
#include <vector>

#include "execution/executor_context.h"
#include "execution/executors/abstract_executor.h"
#include "execution/plans/nested_loop_join_plan.h"
#include "storage/table/tuple.h"

namespace bustub {

/**
 * NestedLoopJoinExecutor executes a nested-loop JOIN on two tables.
 */
class NestedLoopJoinExecutor : public AbstractExecutor {
 public:
  NestedLoopJoinExecutor(ExecutorContext *exec_ctx, const NestedLoopJoinPlanNode *plan,
                         std::unique_ptr<AbstractExecutor> &&left_executor,
                         std::unique_ptr<AbstractExecutor> &&right_executor);

  void Init() override;

  auto Next(std::vector<bustub::Tuple> *tuple_batch, std::vector<bustub::RID> *rid_batch, size_t batch_size)
      -> bool override;

  /** @return The output schema for the insert */
  auto GetOutputSchema() const -> const Schema & override { return plan_->OutputSchema(); };

 private:
  /** The NestedLoopJoin plan node to be executed. */
  const NestedLoopJoinPlanNode *plan_;

  /** Child executor for the left side of join. */
  std::unique_ptr<AbstractExecutor> left_executor_;

  /** Child executor for the right side of join. */
  std::unique_ptr<AbstractExecutor> right_executor_;

  /** Buffered left tuples from left executor. */
  std::vector<Tuple> left_tuples_;

  /** Current offset within buffered left tuples. */
  size_t left_tuple_offset_{0};

  /** Buffered right tuples from right executor. */
  std::vector<Tuple> right_tuples_;

  /** Current offset within buffered right tuples. */
  size_t right_tuple_offset_{0};

  /** The current left tuple being probed against the right side. */
  Tuple current_left_tuple_;

  /** Whether current_left_tuple_ is valid. */
  bool has_current_left_tuple_{false};

  /** Whether the right side has been exhausted for current_left_tuple_. */
  bool right_exhausted_for_current_left_{false};

  /** Whether current left tuple has produced at least one match. */
  bool left_matched_{false};
};

}  // namespace bustub
