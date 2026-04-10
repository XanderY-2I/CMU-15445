//===----------------------------------------------------------------------===//
//
//                         BusTub
//
// delete_executor.cpp
//
// Identification: src/execution/delete_executor.cpp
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
#include "execution/executors/delete_executor.h"
#include "type/value_factory.h"

namespace bustub {

/**
 * Construct a new DeleteExecutor instance.
 * @param exec_ctx The executor context
 * @param plan The delete plan to be executed
 * @param child_executor The child executor that feeds the delete
 */
DeleteExecutor::DeleteExecutor(ExecutorContext *exec_ctx, const DeletePlanNode *plan,
                               std::unique_ptr<AbstractExecutor> &&child_executor)
    : AbstractExecutor(exec_ctx), plan_(plan), child_executor_(std::move(child_executor)) {
  auto table_info = exec_ctx_->GetCatalog()->GetTable(plan_->GetTableOid());
  BUSTUB_ENSURE(table_info != nullptr, "delete target table does not exist");
  table_info_ = table_info.get();
  table_indexes_ = exec_ctx_->GetCatalog()->GetTableIndexes(table_info_->name_);
}

/** Initialize the delete */
void DeleteExecutor::Init() {
  done_ = false;
  child_executor_->Init();
}

/**
 * Yield the number of rows deleted from the table.
 * @param[out] tuple_batch The tuple batch with one integer indicating the number of rows deleted from the table
 * @param[out] rid_batch The next tuple RID batch produced by the delete (ignore, not used)
 * @param batch_size The number of tuples to be included in the batch (default: BUSTUB_BATCH_SIZE)
 * @return `true` if a tuple was produced, `false` if there are no more tuples
 *
 * NOTE: DeleteExecutor::Next() does not use the `rid_batch` out-parameter.
 * NOTE: DeleteExecutor::Next() returns true with the number of deleted rows produced only once.
 */
auto DeleteExecutor::Next(std::vector<bustub::Tuple> *tuple_batch, std::vector<bustub::RID> *rid_batch,
                          size_t batch_size) -> bool {
  tuple_batch->clear();
  rid_batch->clear();

  if (done_) {
    return false;
  }

  std::vector<Tuple> child_tuples;
  std::vector<RID> child_rids;
  auto deleted_rows = 0;

  while (child_executor_->Next(&child_tuples, &child_rids, batch_size)) {
    for (size_t i = 0; i < child_tuples.size(); i++) {
      const auto &rid = child_rids[i];
      auto *txn = exec_ctx_->GetTransaction();
      auto *txn_mgr = exec_ctx_->GetTransactionManager();
      auto temp_ts = txn->GetTransactionTempTs();

      auto [base_meta, base_tuple, undo_link] = GetTupleAndUndoLink(txn_mgr, table_info_->table_.get(), rid);

      if (base_meta.ts_ >= TXN_START_ID && base_meta.ts_ != temp_ts) {
        txn->SetTainted();
        throw ExecutionException("write-write conflict in delete");
      }
      if (base_meta.ts_ < TXN_START_ID && base_meta.ts_ > txn->GetReadTs()) {
        txn->SetTainted();
        throw ExecutionException("write-write conflict in delete");
      }

      if (base_meta.is_deleted_) {
        continue;
      }

      if (base_meta.ts_ == temp_ts) {
        if (undo_link.has_value() && undo_link->prev_txn_ == txn->GetTransactionId()) {
          auto old_log = txn->GetUndoLog(undo_link->prev_log_idx_);
          auto merged_log = GenerateUpdatedUndoLog(&table_info_->schema_, &base_tuple, nullptr, old_log);
          txn->ModifyUndoLog(undo_link->prev_log_idx_, std::move(merged_log));
        }
      } else {
        auto prev_link = undo_link.value_or(UndoLink{});
        auto new_log = GenerateNewUndoLog(&table_info_->schema_, &base_tuple, nullptr, base_meta.ts_, prev_link);
        auto new_link = txn->AppendUndoLog(std::move(new_log));
        txn_mgr->UpdateUndoLink(rid, new_link);
      }

      table_info_->table_->UpdateTupleMeta(TupleMeta{temp_ts, true}, rid);
      txn->AppendWriteSet(table_info_->oid_, rid);
      deleted_rows += 1;
    }
  }

  tuple_batch->emplace_back(std::vector<Value>{ValueFactory::GetIntegerValue(deleted_rows)}, &GetOutputSchema());
  done_ = true;
  return true;
}

}  // namespace bustub
