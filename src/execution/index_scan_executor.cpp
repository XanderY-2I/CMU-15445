//===----------------------------------------------------------------------===//
//
//                         BusTub
//
// index_scan_executor.cpp
//
// Identification: src/execution/index_scan_executor.cpp
//
// Copyright (c) 2015-2025, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//

#include "execution/executors/index_scan_executor.h"
#include "common/macros.h"

#include <unordered_set>

#include "catalog/catalog.h"
#include "catalog/schema.h"
#include "concurrency/transaction_manager.h"
#include "execution/execution_common.h"

namespace bustub {

/**
 * Creates a new index scan executor.
 * @param exec_ctx the executor context
 * @param plan the index scan plan to be executed
 */
IndexScanExecutor::IndexScanExecutor(ExecutorContext *exec_ctx, const IndexScanPlanNode *plan)
    : AbstractExecutor(exec_ctx), plan_(plan) {
  auto table_info = exec_ctx_->GetCatalog()->GetTable(plan_->table_oid_);
  auto index_info = exec_ctx_->GetCatalog()->GetIndex(plan_->GetIndexOid());
  BUSTUB_ENSURE(table_info != nullptr, "index scan target table does not exist");
  BUSTUB_ENSURE(index_info != nullptr, "index scan target index does not exist");
  table_info_ = table_info.get();
  index_info_ = index_info.get();
  tree_ = dynamic_cast<BPlusTreeIndexForTwoIntegerColumn *>(index_info_->index_.get());
  BUSTUB_ENSURE(tree_ != nullptr, "index scan expects b+tree index");
}

void IndexScanExecutor::Init() {
  auto *txn = exec_ctx_->GetTransaction();
  if (txn->GetIsolationLevel() == IsolationLevel::SERIALIZABLE && plan_->filter_predicate_ != nullptr) {
    txn->AppendScanPredicate(plan_->table_oid_, plan_->filter_predicate_);
  }

  point_lookup_rids_.clear();
  point_lookup_pos_ = 0;
  ordered_scan_rids_.clear();
  ordered_scan_pos_ = 0;

  if (!plan_->pred_keys_.empty()) {
    Schema dummy_schema({});
    std::unordered_set<RID> seen;
    for (const auto &pred_key_expr : plan_->pred_keys_) {
      auto key_val = pred_key_expr->Evaluate(nullptr, dummy_schema);
      Tuple key{std::vector<Value>{key_val}, index_info_->index_->GetKeySchema()};
      std::vector<RID> rids;
      tree_->ScanKey(key, &rids, exec_ctx_->GetTransaction());
      for (const auto &rid : rids) {
        if (seen.insert(rid).second) {
          point_lookup_rids_.push_back(rid);
        }
      }
    }
    return;
  }

  for (auto iter = tree_->GetBeginIterator(); !iter.IsEnd(); ++iter) {
    const auto &[key, rid] = *iter;
    (void)key;
    ordered_scan_rids_.push_back(rid);
  }
}

auto IndexScanExecutor::Next(std::vector<bustub::Tuple> *tuple_batch, std::vector<bustub::RID> *rid_batch,
                             size_t batch_size) -> bool {
  tuple_batch->clear();
  rid_batch->clear();

  auto *predicate = plan_->filter_predicate_.get();
  auto *txn = exec_ctx_->GetTransaction();
  auto *txn_mgr = exec_ctx_->GetTransactionManager();
  if (!plan_->pred_keys_.empty()) {
    while (point_lookup_pos_ < point_lookup_rids_.size() && tuple_batch->size() < batch_size) {
      const auto &rid = point_lookup_rids_[point_lookup_pos_++];

      auto [base_meta, base_tuple, undo_link] = GetTupleAndUndoLink(txn_mgr, table_info_->table_.get(), rid);
      auto logs = CollectUndoLogs(rid, base_meta, base_tuple, undo_link, txn, txn_mgr);
      if (!logs.has_value()) {
        continue;
      }

      auto visible_tuple = ReconstructTuple(&table_info_->schema_, base_tuple, base_meta, *logs);
      if (!visible_tuple.has_value()) {
        continue;
      }

      if (predicate != nullptr) {
        auto pred = predicate->Evaluate(&(*visible_tuple), GetOutputSchema());
        if (pred.IsNull() || !pred.GetAs<bool>()) {
          continue;
        }
      }

      tuple_batch->push_back(*visible_tuple);
      rid_batch->push_back(rid);
    }
    return !tuple_batch->empty();
  }

  while (ordered_scan_pos_ < ordered_scan_rids_.size() && tuple_batch->size() < batch_size) {
    const auto &rid = ordered_scan_rids_[ordered_scan_pos_++];

    auto [base_meta, base_tuple, undo_link] = GetTupleAndUndoLink(txn_mgr, table_info_->table_.get(), rid);
    auto logs = CollectUndoLogs(rid, base_meta, base_tuple, undo_link, txn, txn_mgr);
    if (!logs.has_value()) {
      continue;
    }

    auto visible_tuple = ReconstructTuple(&table_info_->schema_, base_tuple, base_meta, *logs);
    if (!visible_tuple.has_value()) {
      continue;
    }

    if (predicate != nullptr) {
      auto pred = predicate->Evaluate(&(*visible_tuple), GetOutputSchema());
      if (pred.IsNull() || !pred.GetAs<bool>()) {
        continue;
      }
    }

    tuple_batch->push_back(*visible_tuple);
    rid_batch->push_back(rid);
  }

  return !tuple_batch->empty();
}

}  // namespace bustub
