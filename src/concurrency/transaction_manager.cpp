//===----------------------------------------------------------------------===//
//
//                         BusTub
//
// transaction_manager.cpp
//
// Identification: src/concurrency/transaction_manager.cpp
//
// Copyright (c) 2015-2025, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//

#include "concurrency/transaction_manager.h"

#include <memory>
#include <mutex>  // NOLINT
#include <optional>
#include <shared_mutex>
#include <unordered_map>
#include <unordered_set>

#include "catalog/catalog.h"
#include "catalog/column.h"
#include "catalog/schema.h"
#include "common/config.h"
#include "common/exception.h"
#include "common/macros.h"
#include "concurrency/transaction.h"
#include "execution/execution_common.h"
#include "storage/table/table_heap.h"
#include "storage/table/tuple.h"
#include "type/type_id.h"
#include "type/value.h"
#include "type/value_factory.h"

namespace bustub {

/**
 * Begins a new transaction.
 * @param isolation_level an optional isolation level of the transaction.
 * @return an initialized transaction
 */
auto TransactionManager::Begin(IsolationLevel isolation_level) -> Transaction * {
  std::unique_lock<std::shared_mutex> l(txn_map_mutex_);
  auto txn_id = next_txn_id_++;
  auto txn = std::make_unique<Transaction>(txn_id, isolation_level);
  auto *txn_ref = txn.get();
  txn_map_.insert(std::make_pair(txn_id, std::move(txn)));

  txn_ref->read_ts_ = last_commit_ts_.load();
  txn_ref->commit_ts_ = INVALID_TS;

  running_txns_.AddTxn(txn_ref->read_ts_);
  return txn_ref;
}

/** @brief Verify if a txn satisfies serializability. We will not test this function and you can change / remove it as
 * you want. */
auto TransactionManager::VerifyTxn(Transaction *txn) -> bool {
  auto latest_read_ts = last_commit_ts_.load();
  auto latest_view_txn = Transaction{txn->GetTransactionId(), IsolationLevel::SNAPSHOT_ISOLATION};
  latest_view_txn.read_ts_ = latest_read_ts;

  const auto &scan_predicates = txn->GetScanPredicates();
  const auto &write_sets = txn->GetWriteSets();
  if (write_sets.empty()) {
    return true;
  }

  for (const auto &[table_oid, predicates] : scan_predicates) {
    auto table_info = catalog_->GetTable(table_oid);
    if (table_info == nullptr) {
      continue;
    }

    const auto write_set_it = write_sets.find(table_oid);
    const auto *write_set =
        write_set_it == write_sets.end() ? nullptr : static_cast<const std::unordered_set<RID> *>(&write_set_it->second);

    auto iter = table_info->table_->MakeEagerIterator();
    while (!iter.IsEnd()) {
      auto rid = iter.GetRID();
      ++iter;

      if (write_set != nullptr && write_set->find(rid) != write_set->end()) {
        continue;
      }

      auto [meta, tuple, undo_link] = GetTupleAndUndoLink(this, table_info->table_.get(), rid);

      auto snapshot_logs = CollectUndoLogs(rid, meta, tuple, undo_link, txn, this);
      auto latest_logs = CollectUndoLogs(rid, meta, tuple, undo_link, &latest_view_txn, this);

      auto snapshot_tuple =
          snapshot_logs.has_value() ? ReconstructTuple(&table_info->schema_, tuple, meta, *snapshot_logs) : std::nullopt;
      auto latest_tuple =
          latest_logs.has_value() ? ReconstructTuple(&table_info->schema_, tuple, meta, *latest_logs) : std::nullopt;

      for (const auto &predicate : predicates) {
        auto eval_predicate = [&](const std::optional<Tuple> &tup) {
          if (!tup.has_value()) {
            return false;
          }
          auto pred = predicate->Evaluate(&(*tup), table_info->schema_);
          if (pred.IsNull()) {
            return false;
          }
          return pred.CompareEquals(ValueFactory::GetBooleanValue(true)) == CmpBool::CmpTrue;
        };

        if (eval_predicate(snapshot_tuple) != eval_predicate(latest_tuple)) {
          return false;
        }
      }
    }
  }

  return true;
}

/**
 * Commits a transaction.
 * @param txn the transaction to commit, the txn will be managed by the txn manager so no need to delete it by
 * yourself
 */
auto TransactionManager::Commit(Transaction *txn) -> bool {
  std::unique_lock<std::mutex> commit_lck(commit_mutex_);

  auto commit_ts = last_commit_ts_.load() + 1;

  if (txn->state_ != TransactionState::RUNNING) {
    throw Exception("txn not in running state");
  }

  if (txn->GetIsolationLevel() == IsolationLevel::SERIALIZABLE) {
    if (!VerifyTxn(txn)) {
      commit_lck.unlock();
      Abort(txn);
      return false;
    }
  }

  std::unique_lock<std::shared_mutex> lck(txn_map_mutex_);

  txn->commit_ts_ = commit_ts;
  last_commit_ts_.store(commit_ts);

  for (const auto &[table_oid, rid_set] : txn->GetWriteSets()) {
    auto table_info = catalog_->GetTable(table_oid);
    BUSTUB_ENSURE(table_info != nullptr, "table not found when committing transaction");
    for (const auto &rid : rid_set) {
      auto meta = table_info->table_->GetTupleMeta(rid);
      meta.ts_ = commit_ts;
      table_info->table_->UpdateTupleMeta(meta, rid);
    }
  }

  txn->state_ = TransactionState::COMMITTED;
  running_txns_.UpdateCommitTs(txn->commit_ts_);
  running_txns_.RemoveTxn(txn->read_ts_);

  return true;
}

/**
 * Aborts a transaction
 * @param txn the transaction to abort, the txn will be managed by the txn manager so no need to delete it by yourself
 */
void TransactionManager::Abort(Transaction *txn) {
  if (txn->state_ != TransactionState::RUNNING && txn->state_ != TransactionState::TAINTED) {
    throw Exception("txn not in running / tainted state");
  }

  std::unique_lock<std::shared_mutex> lck(txn_map_mutex_);

  for (const auto &[table_oid, rid_set] : txn->GetWriteSets()) {
    auto table_info = catalog_->GetTable(table_oid);
    BUSTUB_ENSURE(table_info != nullptr, "table not found when aborting transaction");
    auto indexes = catalog_->GetTableIndexes(table_info->name_);

    for (const auto &rid : rid_set) {
      auto [base_meta, base_tuple, undo_link] = GetTupleAndUndoLink(this, table_info->table_.get(), rid);
      if (base_meta.ts_ != txn->GetTransactionTempTs()) {
        continue;
      }

      std::optional<UndoLink> restored_link = std::nullopt;
      std::optional<Tuple> restored_tuple = std::nullopt;
      TupleMeta restored_meta{0, true};

      if (undo_link.has_value() && undo_link->prev_txn_ == txn->GetTransactionId()) {
        auto undo_log = txn->GetUndoLog(undo_link->prev_log_idx_);
        restored_tuple = ReconstructTuple(&table_info->schema_, base_tuple, base_meta, std::vector<UndoLog>{undo_log});
        restored_meta = TupleMeta{undo_log.ts_, undo_log.is_deleted_};
        if (undo_log.prev_version_.IsValid()) {
          restored_link = undo_log.prev_version_;
        }
      }

      for (const auto &index_info : indexes) {
        auto current_key =
            base_tuple.KeyFromTuple(table_info->schema_, index_info->key_schema_, index_info->index_->GetKeyAttrs());

        if (!base_meta.is_deleted_ && restored_tuple.has_value()) {
          index_info->index_->DeleteEntry(current_key, rid, txn);
        }

        if (restored_tuple.has_value() && !restored_meta.is_deleted_) {
          auto restored_key = restored_tuple->KeyFromTuple(table_info->schema_, index_info->key_schema_,
                                                           index_info->index_->GetKeyAttrs());
          index_info->index_->InsertEntry(restored_key, rid, txn);
        }
      }

      if (restored_tuple.has_value()) {
        UpdateTupleAndUndoLink(this, rid, restored_link, table_info->table_.get(), txn, restored_meta, *restored_tuple);
      } else {
        table_info->table_->UpdateTupleMeta(TupleMeta{0, true}, rid);
        UpdateUndoLink(rid, std::nullopt);
      }
    }
  }

  txn->state_ = TransactionState::ABORTED;
  running_txns_.RemoveTxn(txn->read_ts_);
}

/** @brief Stop-the-world garbage collection. Will be called only when all transactions are not accessing the table
 * heap. */
void TransactionManager::GarbageCollection() {
  auto watermark = running_txns_.GetWatermark();
  std::unordered_set<txn_id_t> needed_txns;

  std::unique_lock<std::shared_mutex> txn_lck(txn_map_mutex_);

  for (const auto &table_name : catalog_->GetTableNames()) {
    auto table_info = catalog_->GetTable(table_name);
    if (table_info == nullptr) {
      continue;
    }

    auto iter = table_info->table_->MakeEagerIterator();
    while (!iter.IsEnd()) {
      auto rid = iter.GetRID();
      auto [base_meta, base_tuple, undo_link] = GetTupleAndUndoLink(this, table_info->table_.get(), rid);
      ++iter;

      if (!undo_link.has_value() || !undo_link->IsValid()) {
        continue;
      }

      if (base_meta.ts_ < TXN_START_ID && base_meta.ts_ <= watermark) {
        UpdateUndoLink(rid, std::nullopt);
        continue;
      }

      auto cur_link = *undo_link;
      while (cur_link.IsValid()) {
        auto txn_it = txn_map_.find(cur_link.prev_txn_);
        if (txn_it == txn_map_.end()) {
          break;
        }

        needed_txns.insert(cur_link.prev_txn_);
        auto undo_log = txn_it->second->GetUndoLog(cur_link.prev_log_idx_);
        if (undo_log.ts_ <= watermark) {
          if (undo_log.prev_version_.IsValid()) {
            undo_log.prev_version_ = UndoLink{};
            txn_it->second->ModifyUndoLog(cur_link.prev_log_idx_, std::move(undo_log));
          }
          break;
        }
        cur_link = undo_log.prev_version_;
      }
    }
  }

  for (auto it = txn_map_.begin(); it != txn_map_.end();) {
    auto state = it->second->GetTransactionState();
    if (state != TransactionState::RUNNING && state != TransactionState::TAINTED &&
        needed_txns.find(it->first) == needed_txns.end()) {
      it = txn_map_.erase(it);
      continue;
    }
    ++it;
  }
}

}  // namespace bustub
