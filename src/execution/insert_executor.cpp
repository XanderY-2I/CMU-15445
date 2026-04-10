//===----------------------------------------------------------------------===//
//
//                         BusTub
//
// insert_executor.cpp
//
// Identification: src/execution/insert_executor.cpp
//
// Copyright (c) 2015-2025, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//

#include <memory>

#include "common/config.h"
#include "common/exception.h"
#include "common/macros.h"
#include "concurrency/transaction_manager.h"

#include "execution/execution_common.h"
#include "execution/executors/insert_executor.h"
#include "type/value_factory.h"

namespace bustub {

/**
 * Construct a new InsertExecutor instance.
 * @param exec_ctx The executor context
 * @param plan The insert plan to be executed
 * @param child_executor The child executor from which inserted tuples are pulled
 */
InsertExecutor::InsertExecutor(ExecutorContext *exec_ctx, const InsertPlanNode *plan,
                               std::unique_ptr<AbstractExecutor> &&child_executor)
    : AbstractExecutor(exec_ctx), plan_(plan), child_executor_(std::move(child_executor)) {
  auto table_info = exec_ctx_->GetCatalog()->GetTable(plan_->GetTableOid());
  BUSTUB_ENSURE(table_info != nullptr, "insert target table does not exist");
  table_info_ = table_info.get();
  table_indexes_ = exec_ctx_->GetCatalog()->GetTableIndexes(table_info_->name_);
}

/** Initialize the insert */
void InsertExecutor::Init() {
  done_ = false;
  child_executor_->Init();
}

/**
 * Yield the number of rows inserted into the table.
 * @param[out] tuple_batch The tuple batch with one integer indicating the number of rows inserted into the table
 * @param[out] rid_batch The next tuple RID batch produced by the insert (ignore, not used)
 * @param batch_size The number of tuples to be included in the batch (default: BUSTUB_BATCH_SIZE)
 * @return `true` if a tuple was produced, `false` if there are no more tuples
 *
 * NOTE: InsertExecutor::Next() does not use the `rid_batch` out-parameter.
 * NOTE: InsertExecutor::Next() returns true with the number of inserted rows produced only once.
 */
auto InsertExecutor::Next(std::vector<bustub::Tuple> *tuple_batch, std::vector<bustub::RID> *rid_batch,
                          size_t batch_size) -> bool {
  tuple_batch->clear();
  rid_batch->clear();

  if (done_) {
    return false;
  }

  std::vector<Tuple> child_tuples;
  std::vector<RID> child_rids;
  auto inserted_rows = 0;
  while (child_executor_->Next(&child_tuples, &child_rids, batch_size)) {
    for (const auto &tuple : child_tuples) {
      auto *txn = exec_ctx_->GetTransaction();
      auto *txn_mgr = exec_ctx_->GetTransactionManager();
      auto temp_ts = txn->GetTransactionTempTs();

      std::optional<RID> reuse_rid = std::nullopt;
      std::vector<Tuple> keys;
      keys.reserve(table_indexes_.size());
      for (const auto &index_info : table_indexes_) {
        auto key = tuple.KeyFromTuple(table_info_->schema_, index_info->key_schema_, index_info->index_->GetKeyAttrs());
        keys.push_back(key);

        std::vector<RID> rids;
        index_info->index_->ScanKey(key, &rids, txn);
        if (!rids.empty()) {
          reuse_rid = rids[0];
        }
      }

      if (reuse_rid.has_value()) {
        auto [base_meta, base_tuple, undo_link] = GetTupleAndUndoLink(txn_mgr, table_info_->table_.get(), *reuse_rid);

        if (base_meta.ts_ >= TXN_START_ID && base_meta.ts_ != temp_ts) {
          txn->SetTainted();
          throw ExecutionException("write-write conflict in insert");
        }
        if (base_meta.ts_ < TXN_START_ID && base_meta.ts_ > txn->GetReadTs()) {
          txn->SetTainted();
          throw ExecutionException("write-write conflict in insert");
        }

        auto logs = CollectUndoLogs(*reuse_rid, base_meta, base_tuple, undo_link, txn, txn_mgr);
        if (logs.has_value()) {
          auto visible = ReconstructTuple(&table_info_->schema_, base_tuple, base_meta, *logs);
          if (visible.has_value()) {
            txn->SetTainted();
            throw ExecutionException("duplicate key in insert");
          }
        }

        if (base_meta.ts_ == temp_ts) {
          if (undo_link.has_value() && undo_link->prev_txn_ == txn->GetTransactionId()) {
            auto old_log = txn->GetUndoLog(undo_link->prev_log_idx_);
            auto merged_log = GenerateUpdatedUndoLog(&table_info_->schema_, nullptr, &tuple, old_log);
            txn->ModifyUndoLog(undo_link->prev_log_idx_, std::move(merged_log));
          }
        } else {
          auto prev_link = undo_link.value_or(UndoLink{});
          auto new_log = GenerateNewUndoLog(&table_info_->schema_, nullptr, &tuple, base_meta.ts_, prev_link);
          auto new_link = txn->AppendUndoLog(std::move(new_log));
          txn_mgr->UpdateUndoLink(*reuse_rid, new_link);
        }

        table_info_->table_->UpdateTupleInPlace(TupleMeta{temp_ts, false}, tuple, *reuse_rid);
        txn->AppendWriteSet(table_info_->oid_, *reuse_rid);
        inserted_rows += 1;
        continue;
      }

      auto rid = table_info_->table_->InsertTuple(TupleMeta{temp_ts, false}, tuple, exec_ctx_->GetLockManager(), txn,
                                                  table_info_->oid_);
      if (!rid.has_value()) {
        continue;
      }

      txn->AppendWriteSet(table_info_->oid_, rid.value());

      for (size_t idx = 0; idx < table_indexes_.size(); idx++) {
        auto ok = table_indexes_[idx]->index_->InsertEntry(keys[idx], rid.value(), txn);
        if (!ok) {
          txn->SetTainted();
          throw ExecutionException("duplicate key in insert");
        }
      }
      inserted_rows += 1;
    }
  }

  tuple_batch->emplace_back(std::vector<Value>{ValueFactory::GetIntegerValue(inserted_rows)}, &GetOutputSchema());
  done_ = true;
  return true;
}

}  // namespace bustub
