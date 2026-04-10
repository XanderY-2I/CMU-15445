//===----------------------------------------------------------------------===//
//
//                         BusTub
//
// nested_loop_join_executor.cpp
//
// Identification: src/execution/nested_loop_join_executor.cpp
//
// Copyright (c) 2015-2025, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//

#include "execution/executors/nested_loop_join_executor.h"
#include "binder/table_ref/bound_join_ref.h"
#include "common/exception.h"
#include "common/macros.h"
#include "type/value_factory.h"

namespace bustub {

/**
 * Construct a new NestedLoopJoinExecutor instance.
 * @param exec_ctx The executor context
 * @param plan The nested loop join plan to be executed
 * @param left_executor The child executor that produces tuple for the left side of join
 * @param right_executor The child executor that produces tuple for the right side of join
 */
NestedLoopJoinExecutor::NestedLoopJoinExecutor(ExecutorContext *exec_ctx, const NestedLoopJoinPlanNode *plan,
                                               std::unique_ptr<AbstractExecutor> &&left_executor,
                                               std::unique_ptr<AbstractExecutor> &&right_executor)
    : AbstractExecutor(exec_ctx),
      plan_(plan),
      left_executor_(std::move(left_executor)),
      right_executor_(std::move(right_executor)) {
  if (plan->GetJoinType() != JoinType::LEFT && plan->GetJoinType() != JoinType::INNER) {
    // Note for Spring 2025: You ONLY need to implement left join and inner join.
    throw bustub::NotImplementedException(fmt::format("join type {} not supported", plan->GetJoinType()));
  }
}

/** Initialize the join */
void NestedLoopJoinExecutor::Init() {
  left_executor_->Init();
  right_executor_->Init();

  left_tuples_.clear();
  right_tuples_.clear();
  left_tuple_offset_ = 0;
  right_tuple_offset_ = 0;
  has_current_left_tuple_ = false;
  right_exhausted_for_current_left_ = false;
  left_matched_ = false;
}

/**
 * Yield the next tuple batch from the join.
 * @param[out] tuple_batch The next tuple batch produced by the join
 * @param[out] rid_batch The next tuple RID batch produced by the join
 * @param batch_size The number of tuples to be included in the batch (default: BUSTUB_BATCH_SIZE)
 * @return `true` if a tuple was produced, `false` if there are no more tuples
 */
auto NestedLoopJoinExecutor::Next(std::vector<bustub::Tuple> *tuple_batch, std::vector<bustub::RID> *rid_batch,
                                  size_t batch_size) -> bool {
  tuple_batch->clear();
  rid_batch->clear();

  const auto &left_schema = left_executor_->GetOutputSchema();
  const auto &right_schema = right_executor_->GetOutputSchema();

  auto make_joined_tuple = [&](const Tuple &left_tuple, const Tuple *right_tuple) {
    std::vector<Value> values;
    values.reserve(left_schema.GetColumnCount() + right_schema.GetColumnCount());
    for (uint32_t i = 0; i < left_schema.GetColumnCount(); i++) {
      values.push_back(left_tuple.GetValue(&left_schema, i));
    }
    if (right_tuple == nullptr) {
      for (uint32_t i = 0; i < right_schema.GetColumnCount(); i++) {
        values.push_back(ValueFactory::GetNullValueByType(right_schema.GetColumn(i).GetType()));
      }
    } else {
      for (uint32_t i = 0; i < right_schema.GetColumnCount(); i++) {
        values.push_back(right_tuple->GetValue(&right_schema, i));
      }
    }
    tuple_batch->emplace_back(values, &GetOutputSchema());
    rid_batch->emplace_back(RID{});
  };

  while (tuple_batch->size() < batch_size) {
    if (!has_current_left_tuple_) {
      while (left_tuple_offset_ >= left_tuples_.size()) {
        std::vector<RID> left_rids;
        if (!left_executor_->Next(&left_tuples_, &left_rids, BUSTUB_BATCH_SIZE)) {
          return !tuple_batch->empty();
        }
        left_tuple_offset_ = 0;
      }

      current_left_tuple_ = left_tuples_[left_tuple_offset_++];
      has_current_left_tuple_ = true;
      left_matched_ = false;
      right_exhausted_for_current_left_ = false;
      right_tuples_.clear();
      right_tuple_offset_ = 0;
      right_executor_->Init();
    }

    while (!right_exhausted_for_current_left_ && tuple_batch->size() < batch_size) {
      while (right_tuple_offset_ >= right_tuples_.size()) {
        std::vector<RID> right_rids;
        if (!right_executor_->Next(&right_tuples_, &right_rids, BUSTUB_BATCH_SIZE)) {
          right_exhausted_for_current_left_ = true;
          break;
        }
        right_tuple_offset_ = 0;
      }

      if (right_exhausted_for_current_left_) {
        break;
      }

      const auto &right_tuple = right_tuples_[right_tuple_offset_++];
      bool passed = true;
      if (plan_->Predicate() != nullptr) {
        auto pred = plan_->Predicate()->EvaluateJoin(&current_left_tuple_, left_schema, &right_tuple, right_schema);
        passed = !pred.IsNull() && pred.GetAs<bool>();
      }

      if (passed) {
        left_matched_ = true;
        make_joined_tuple(current_left_tuple_, &right_tuple);
      }
    }

    if (right_exhausted_for_current_left_) {
      if (plan_->GetJoinType() == JoinType::LEFT && !left_matched_ && tuple_batch->size() < batch_size) {
        make_joined_tuple(current_left_tuple_, nullptr);
      }
      has_current_left_tuple_ = false;
    }
  }

  return !tuple_batch->empty();
}

}  // namespace bustub
