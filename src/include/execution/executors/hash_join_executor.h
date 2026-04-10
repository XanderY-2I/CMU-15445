//===----------------------------------------------------------------------===//
//
//                         BusTub
//
// hash_join_executor.h
//
// Identification: src/include/execution/executors/hash_join_executor.h
//
// Copyright (c) 2015-2025, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//

#pragma once

#include <memory>
#include <unordered_map>
#include <vector>

#include "common/util/hash_util.h"
#include "execution/executor_context.h"
#include "execution/executors/abstract_executor.h"
#include "execution/plans/hash_join_plan.h"
#include "storage/table/tuple.h"

namespace bustub {

/**
 * HashJoinExecutor executes a nested-loop JOIN on two tables.
 */
class HashJoinExecutor : public AbstractExecutor {
 public:
  HashJoinExecutor(ExecutorContext *exec_ctx, const HashJoinPlanNode *plan,
                   std::unique_ptr<AbstractExecutor> &&left_child, std::unique_ptr<AbstractExecutor> &&right_child);

  void Init() override;

  auto Next(std::vector<bustub::Tuple> *tuple_batch, std::vector<bustub::RID> *rid_batch, size_t batch_size)
      -> bool override;

  /** @return The output schema for the join */
  auto GetOutputSchema() const -> const Schema & override { return plan_->OutputSchema(); };

 private:
  struct JoinKey {
    std::vector<Value> vals_;

    auto operator==(const JoinKey &other) const -> bool {
      if (vals_.size() != other.vals_.size()) {
        return false;
      }
      for (size_t i = 0; i < vals_.size(); i++) {
        if (vals_[i].IsNull() || other.vals_[i].IsNull()) {
          return false;
        }
        if (vals_[i].CompareEquals(other.vals_[i]) != CmpBool::CmpTrue) {
          return false;
        }
      }
      return true;
    }
  };

  struct JoinKeyHash {
    auto operator()(const JoinKey &key) const -> std::size_t {
      size_t hash = 0;
      for (const auto &val : key.vals_) {
        if (!val.IsNull()) {
          hash = HashUtil::CombineHashes(hash, HashUtil::HashValue(&val));
        }
      }
      return hash;
    }
  };

  /** The HashJoin plan node to be executed. */
  const HashJoinPlanNode *plan_;

  /** Left child executor. */
  std::unique_ptr<AbstractExecutor> left_child_;

  /** Right child executor. */
  std::unique_ptr<AbstractExecutor> right_child_;

  /** Materialized hash join output tuples. */
  std::vector<Tuple> output_tuples_;

  /** Output cursor. */
  size_t output_pos_{0};
};

}  // namespace bustub
