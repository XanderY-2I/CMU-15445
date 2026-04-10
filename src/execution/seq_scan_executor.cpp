//===----------------------------------------------------------------------===//
//
//                         BusTub
//
// seq_scan_executor.cpp
//
// Identification: src/execution/seq_scan_executor.cpp
//
// Copyright (c) 2015-2025, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//

#include "execution/executors/seq_scan_executor.h"
#include "common/macros.h"

#include "concurrency/transaction_manager.h"

#include "execution/execution_common.h"

#include "type/value_factory.h"

namespace bustub {

/**
 * Construct a new SeqScanExecutor instance.
 * @param exec_ctx The executor context
 * @param plan The sequential scan plan to be executed
 */
SeqScanExecutor::SeqScanExecutor(ExecutorContext *exec_ctx, const SeqScanPlanNode *plan) : AbstractExecutor(exec_ctx) {
  plan_ = plan;
  auto table_info = exec_ctx_->GetCatalog()->GetTable(plan_->GetTableOid());
  BUSTUB_ENSURE(table_info != nullptr, "seq scan target table does not exist");
  table_info_ = table_info.get();
}

/** Initialize the sequential scan */
void SeqScanExecutor::Init() {
  auto *txn = exec_ctx_->GetTransaction();
  if (txn->GetIsolationLevel() == IsolationLevel::SERIALIZABLE && plan_->filter_predicate_ != nullptr) {
    txn->AppendScanPredicate(plan_->GetTableOid(), plan_->filter_predicate_);
  }
  iter_.emplace(table_info_->table_->MakeIterator());
}

/**
 * Yield the next tuple batch from the seq scan.
 * @param[out] tuple_batch The next tuple batch produced by the scan
 * @param[out] rid_batch The next tuple RID batch produced by the scan
 * @param batch_size The number of tuples to be included in the batch (default: BUSTUB_BATCH_SIZE)
 * @return `true` if a tuple was produced, `false` if there are no more tuples
 */
auto SeqScanExecutor::Next(std::vector<bustub::Tuple> *tuple_batch, std::vector<bustub::RID> *rid_batch,
                           size_t batch_size) -> bool {
  tuple_batch->clear();
  rid_batch->clear();

  auto *predicate = plan_->filter_predicate_.get();
  auto *txn = exec_ctx_->GetTransaction();
  auto *txn_mgr = exec_ctx_->GetTransactionManager();
  while (iter_.has_value() && !iter_->IsEnd() && tuple_batch->size() < batch_size) {
    auto rid = iter_->GetRID();
    auto [meta, tuple, undo_link] = GetTupleAndUndoLink(txn_mgr, table_info_->table_.get(), rid);
    ++(*iter_);

    auto undo_logs = CollectUndoLogs(rid, meta, tuple, undo_link, txn, txn_mgr);
    if (!undo_logs.has_value()) {
      continue;
    }

    auto visible_tuple = ReconstructTuple(&table_info_->schema_, tuple, meta, *undo_logs);
    if (!visible_tuple.has_value()) {
      continue;
    }

    if (predicate != nullptr) {
      auto pred = predicate->Evaluate(&(*visible_tuple), GetOutputSchema());
      if (pred.IsNull() || pred.CompareEquals(ValueFactory::GetBooleanValue(true)) != CmpBool::CmpTrue) {
        continue;
      }
    }

    tuple_batch->push_back(*visible_tuple);
    rid_batch->push_back(rid);
  }

  return !tuple_batch->empty();
}

}  // namespace bustub
