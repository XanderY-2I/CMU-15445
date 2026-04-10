//===----------------------------------------------------------------------===//
//
//                         BusTub
//
// index_scan_executor.h
//
// Identification: src/include/execution/executors/index_scan_executor.h
//
// Copyright (c) 2015-2025, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//

#pragma once

#include <vector>

#include "common/rid.h"
#include "execution/executor_context.h"
#include "execution/executors/abstract_executor.h"
#include "execution/plans/index_scan_plan.h"
#include "storage/index/b_plus_tree_index.h"
#include "storage/table/tuple.h"

namespace bustub {

/**
 * IndexScanExecutor executes an index scan over a table.
 */

class IndexScanExecutor : public AbstractExecutor {
 public:
  IndexScanExecutor(ExecutorContext *exec_ctx, const IndexScanPlanNode *plan);

  auto GetOutputSchema() const -> const Schema & override { return plan_->OutputSchema(); }

  void Init() override;

  auto Next(std::vector<bustub::Tuple> *tuple_batch, std::vector<bustub::RID> *rid_batch, size_t batch_size)
      -> bool override;

 private:
  /** The index scan plan node to be executed. */
  const IndexScanPlanNode *plan_;

  /** Metadata identifying the table being scanned. */
  const TableInfo *table_info_{nullptr};

  /** Metadata identifying the index being scanned. */
  const IndexInfo *index_info_{nullptr};

  /** The concrete b+tree index type used in this project. */
  BPlusTreeIndexForTwoIntegerColumn *tree_{nullptr};

  /** Point lookup result RIDs extracted from pred_keys_. */
  std::vector<RID> point_lookup_rids_;

  /** Current offset in point_lookup_rids_. */
  size_t point_lookup_pos_{0};

  /** Ordered scan result RIDs extracted from index iterator. */
  std::vector<RID> ordered_scan_rids_;

  /** Current offset in ordered_scan_rids_. */
  size_t ordered_scan_pos_{0};
};
}  // namespace bustub
