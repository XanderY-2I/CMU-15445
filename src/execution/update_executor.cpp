//===----------------------------------------------------------------------===//
//
//                         BusTub
//
// update_executor.cpp
//
// Identification: src/execution/update_executor.cpp
//
// Copyright (c) 2015-2025, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//

#include <memory>
#include <utility>

#include "common/exception.h"
#include "common/config.h"
#include "common/macros.h"
#include "concurrency/transaction_manager.h"

#include "execution/execution_common.h"
#include "execution/executors/update_executor.h"
#include "type/value_factory.h"

namespace bustub {

/**
 * Construct a new UpdateExecutor instance.
 * @param exec_ctx The executor context
 * @param plan The update plan to be executed
 * @param child_executor The child executor that feeds the update
 */
UpdateExecutor::UpdateExecutor(ExecutorContext *exec_ctx, const UpdatePlanNode *plan,
                               std::unique_ptr<AbstractExecutor> &&child_executor)
    : AbstractExecutor(exec_ctx), plan_(plan), child_executor_(std::move(child_executor)) {
  auto table_info = exec_ctx_->GetCatalog()->GetTable(plan_->GetTableOid());
  BUSTUB_ENSURE(table_info != nullptr, "update target table does not exist");
  table_info_ = table_info.get();
  table_indexes_ = exec_ctx_->GetCatalog()->GetTableIndexes(table_info_->name_);
}

/** Initialize the update */
void UpdateExecutor::Init() {
  done_ = false;
  child_executor_->Init();
}

/**
 * Yield the number of rows updated in the table.
 * @param[out] tuple_batch The tuple batch with one integer indicating the number of rows updated in the table
 * @param[out] rid_batch The next tuple RID batch produced by the update (ignore, not used)
 * @param batch_size The number of tuples to be included in the batch (default: BUSTUB_BATCH_SIZE)
 * @return `true` if a tuple was produced, `false` if there are no more tuples
 *
 * NOTE: UpdateExecutor::Next() does not use the `rid_batch` out-parameter.
 * NOTE: UpdateExecutor::Next() returns true with the number of updated rows produced only once.
 */
auto UpdateExecutor::Next(std::vector<bustub::Tuple> *tuple_batch, std::vector<bustub::RID> *rid_batch,
                          size_t batch_size) -> bool {
  tuple_batch->clear();
  rid_batch->clear();

  if (done_) {
    return false;
  }

  std::vector<Tuple> child_tuples;
  std::vector<RID> child_rids;
  std::vector<std::pair<IndexInfo *, std::pair<Tuple, RID>>> deferred_index_inserts;
  auto updated_rows = 0;

  while (child_executor_->Next(&child_tuples, &child_rids, batch_size)) {
    for (size_t i = 0; i < child_tuples.size(); i++) {
      const auto &old_tuple = child_tuples[i];
      const auto &old_rid = child_rids[i];
      auto *txn = exec_ctx_->GetTransaction();
      auto *txn_mgr = exec_ctx_->GetTransactionManager();
      auto temp_ts = txn->GetTransactionTempTs();

      auto [base_meta, base_tuple, undo_link] = GetTupleAndUndoLink(txn_mgr, table_info_->table_.get(), old_rid);

      if (base_meta.ts_ >= TXN_START_ID && base_meta.ts_ != temp_ts) {
        txn->SetTainted();
        throw ExecutionException("write-write conflict in update");
      }
      if (base_meta.ts_ < TXN_START_ID && base_meta.ts_ > txn->GetReadTs()) {
        txn->SetTainted();
        throw ExecutionException("write-write conflict in update");
      }

      std::vector<Value> new_values;
      new_values.reserve(table_info_->schema_.GetColumnCount());
      for (const auto &expr : plan_->target_expressions_) {
        new_values.emplace_back(expr->Evaluate(&old_tuple, child_executor_->GetOutputSchema()));
      }
      Tuple new_tuple{new_values, &table_info_->schema_};

      if (!base_meta.is_deleted_ && IsTupleContentEqual(base_tuple, new_tuple)) {
        continue;
      }

      if (base_meta.ts_ == temp_ts) {
        if (undo_link.has_value() && undo_link->prev_txn_ == txn->GetTransactionId()) {
          auto old_log = txn->GetUndoLog(undo_link->prev_log_idx_);
          auto merged_log = GenerateUpdatedUndoLog(&table_info_->schema_, &base_tuple, &new_tuple, old_log);
          txn->ModifyUndoLog(undo_link->prev_log_idx_, std::move(merged_log));
        }
      } else {
        auto prev_link = undo_link.value_or(UndoLink{});
        auto new_log = GenerateNewUndoLog(&table_info_->schema_, &base_tuple, &new_tuple, base_meta.ts_, prev_link);
        auto new_link = txn->AppendUndoLog(std::move(new_log));
        txn_mgr->UpdateUndoLink(old_rid, new_link);
      }

      for (const auto &index_info : table_indexes_) {
        auto old_key =
            base_tuple.KeyFromTuple(table_info_->schema_, index_info->key_schema_, index_info->index_->GetKeyAttrs());
        auto new_key =
            new_tuple.KeyFromTuple(table_info_->schema_, index_info->key_schema_, index_info->index_->GetKeyAttrs());
        if (!IsTupleContentEqual(old_key, new_key)) {
          index_info->index_->DeleteEntry(old_key, old_rid, txn);
          deferred_index_inserts.emplace_back(index_info.get(), std::make_pair(new_key, old_rid));
        }
      }

      table_info_->table_->UpdateTupleInPlace(TupleMeta{temp_ts, false}, new_tuple, old_rid);
      txn->AppendWriteSet(table_info_->oid_, old_rid);

      updated_rows += 1;
    }
  }

  for (const auto &[index_info, key_rid] : deferred_index_inserts) {
    const auto &[new_key, rid] = key_rid;
    auto ok = index_info->index_->InsertEntry(new_key, rid, exec_ctx_->GetTransaction());
    if (!ok) {
      exec_ctx_->GetTransaction()->SetTainted();
      throw ExecutionException("duplicate key in update");
    }
  }

  tuple_batch->emplace_back(std::vector<Value>{ValueFactory::GetIntegerValue(updated_rows)}, &GetOutputSchema());
  done_ = true;
  return true;
}

}  // namespace bustub
