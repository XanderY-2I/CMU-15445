//===----------------------------------------------------------------------===//
//
//                         BusTub
//
// execution_common.cpp
//
// Identification: src/execution/execution_common.cpp
//
// Copyright (c) 2015-2025, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//

#include "execution/execution_common.h"

#include <optional>

#include "catalog/catalog.h"
#include "common/macros.h"
#include "concurrency/transaction_manager.h"
#include "fmt/core.h"
#include "storage/table/table_heap.h"

namespace bustub {

TupleComparator::TupleComparator(std::vector<OrderBy> order_bys) : order_bys_(std::move(order_bys)) {}

/** TODO(P3): Implement the comparison method */
auto TupleComparator::operator()(const SortEntry &entry_a, const SortEntry &entry_b) const -> bool {
  const auto &key_a = entry_a.first;
  const auto &key_b = entry_b.first;

  for (size_t i = 0; i < order_bys_.size(); i++) {
    const auto &[order_type, null_type, expr] = order_bys_[i];
    (void)expr;
    const auto &a = key_a[i];
    const auto &b = key_b[i];

    if (a.IsNull() && b.IsNull()) {
      continue;
    }

    auto nulls_first = false;
    if (null_type == OrderByNullType::NULLS_FIRST) {
      nulls_first = true;
    } else if (null_type == OrderByNullType::NULLS_LAST) {
      nulls_first = false;
    } else {
      nulls_first = (order_type == OrderByType::ASC || order_type == OrderByType::DEFAULT);
    }

    if (a.IsNull() || b.IsNull()) {
      if (a.IsNull() && !b.IsNull()) {
        return nulls_first;
      }
      if (!a.IsNull() && b.IsNull()) {
        return !nulls_first;
      }
    }

    if (a.CompareEquals(b) == CmpBool::CmpTrue) {
      continue;
    }

    const auto asc = (order_type == OrderByType::ASC || order_type == OrderByType::DEFAULT);
    if (asc) {
      return a.CompareLessThan(b) == CmpBool::CmpTrue;
    }
    return a.CompareGreaterThan(b) == CmpBool::CmpTrue;
  }

  return false;
}

/**
 * Generate sort key for a tuple based on the order by expressions.
 *
 * TODO(P3): Implement this method.
 */
auto GenerateSortKey(const Tuple &tuple, const std::vector<OrderBy> &order_bys, const Schema &schema) -> SortKey {
  SortKey key;
  key.reserve(order_bys.size());
  for (const auto &[order_type, null_type, expr] : order_bys) {
    (void)order_type;
    (void)null_type;
    key.emplace_back(expr->Evaluate(&tuple, schema));
  }
  return key;
}

/**
 * Above are all you need for P3.
 * You can ignore the remaining part of this file until P4.
 */

/**
 * @brief Reconstruct a tuple by applying the provided undo logs from the base tuple. All logs in the undo_logs are
 * applied regardless of the timestamp
 *
 * @param schema The schema of the base tuple and the returned tuple.
 * @param base_tuple The base tuple to start the reconstruction from.
 * @param base_meta The metadata of the base tuple.
 * @param undo_logs The list of undo logs to apply during the reconstruction, the front is applied first.
 * @return An optional tuple that represents the reconstructed tuple. If the tuple is deleted as the result, returns
 * std::nullopt.
 */
auto ReconstructTuple(const Schema *schema, const Tuple &base_tuple, const TupleMeta &base_meta,
                      const std::vector<UndoLog> &undo_logs) -> std::optional<Tuple> {
  std::vector<Value> values;
  values.reserve(schema->GetColumnCount());
  for (uint32_t i = 0; i < schema->GetColumnCount(); i++) {
    values.push_back(base_tuple.GetValue(schema, i));
  }

  auto is_deleted = base_meta.is_deleted_;
  for (const auto &undo_log : undo_logs) {
    is_deleted = undo_log.is_deleted_;

    std::vector<Column> partial_columns;
    partial_columns.reserve(schema->GetColumnCount());
    for (uint32_t i = 0; i < schema->GetColumnCount(); i++) {
      if (undo_log.modified_fields_[i]) {
        partial_columns.push_back(schema->GetColumn(i));
      }
    }

    Schema partial_schema{partial_columns};
    uint32_t partial_idx = 0;
    for (uint32_t i = 0; i < schema->GetColumnCount(); i++) {
      if (undo_log.modified_fields_[i]) {
        values[i] = undo_log.tuple_.GetValue(&partial_schema, partial_idx);
        partial_idx += 1;
      }
    }
  }

  if (is_deleted) {
    return std::nullopt;
  }

  return Tuple{values, schema};
}

/**
 * @brief Collects the undo logs sufficient to reconstruct the tuple w.r.t. the txn.
 *
 * @param rid The RID of the tuple.
 * @param base_meta The metadata of the base tuple.
 * @param base_tuple The base tuple.
 * @param undo_link The undo link to the latest undo log.
 * @param txn The transaction.
 * @param txn_mgr The transaction manager.
 * @return An optional vector of undo logs to pass to ReconstructTuple(). std::nullopt if the tuple did not exist at the
 * time.
 */
auto CollectUndoLogs(RID rid, const TupleMeta &base_meta, const Tuple &base_tuple, std::optional<UndoLink> undo_link,
                     Transaction *txn, TransactionManager *txn_mgr) -> std::optional<std::vector<UndoLog>> {
  (void)rid;
  (void)base_tuple;

  const auto read_ts = txn->GetReadTs();
  const auto temp_ts = txn->GetTransactionTempTs();

  if (base_meta.ts_ == temp_ts) {
    if (base_meta.is_deleted_) {
      return std::nullopt;
    }
    return std::vector<UndoLog>{};
  }

  if (base_meta.ts_ < TXN_START_ID && base_meta.ts_ <= read_ts) {
    if (base_meta.is_deleted_) {
      return std::nullopt;
    }
    return std::vector<UndoLog>{};
  }

  std::vector<UndoLog> logs;
  while (true) {
    if (!undo_link.has_value() || !undo_link->IsValid()) {
      return std::nullopt;
    }

    auto log_opt = txn_mgr->GetUndoLogOptional(*undo_link);
    if (!log_opt.has_value()) {
      return std::nullopt;
    }

    logs.push_back(*log_opt);
    if (log_opt->ts_ <= read_ts) {
      break;
    }
    undo_link = log_opt->prev_version_;
  }

  return logs;
}

/**
 * @brief Generates a new undo log as the transaction tries to modify this tuple at the first time.
 *
 * @param schema The schema of the table.
 * @param base_tuple The base tuple before the update, the one retrieved from the table heap. nullptr if the tuple is
 * deleted.
 * @param target_tuple The target tuple after the update. nullptr if this is a deletion.
 * @param ts The timestamp of the base tuple.
 * @param prev_version The undo link to the latest undo log of this tuple.
 * @return The generated undo log.
 */
auto GenerateNewUndoLog(const Schema *schema, const Tuple *base_tuple, const Tuple *target_tuple, timestamp_t ts,
                        UndoLink prev_version) -> UndoLog {
  const auto col_num = schema->GetColumnCount();
  std::vector<bool> modified_fields(col_num, false);
  std::vector<Column> undo_columns;
  std::vector<Value> undo_values;

  auto append_old_value = [&](uint32_t col_idx) {
    modified_fields[col_idx] = true;
    undo_columns.push_back(schema->GetColumn(col_idx));
    undo_values.push_back(base_tuple->GetValue(schema, col_idx));
  };

  bool is_deleted = false;
  if (base_tuple == nullptr && target_tuple != nullptr) {
    is_deleted = true;
  } else if (base_tuple != nullptr && target_tuple == nullptr) {
    for (uint32_t i = 0; i < col_num; i++) {
      append_old_value(i);
    }
  } else if (base_tuple != nullptr && target_tuple != nullptr) {
    for (uint32_t i = 0; i < col_num; i++) {
      auto base_val = base_tuple->GetValue(schema, i);
      auto target_val = target_tuple->GetValue(schema, i);
      if (!base_val.CompareExactlyEquals(target_val)) {
        append_old_value(i);
      }
    }
  } else {
    is_deleted = true;
  }

  auto undo_schema = Schema{undo_columns};
  auto undo_tuple = Tuple{undo_values, &undo_schema};
  return UndoLog{is_deleted, std::move(modified_fields), undo_tuple, ts, prev_version};
}

/**
 * @brief Generate the updated undo log to replace the old one, whereas the tuple is already modified by this txn once.
 *
 * @param schema The schema of the table.
 * @param base_tuple The base tuple before the update, the one retrieved from the table heap. nullptr if the tuple is
 * deleted.
 * @param target_tuple The target tuple after the update. nullptr if this is a deletion.
 * @param log The original undo log.
 * @return The updated undo log.
 */
auto GenerateUpdatedUndoLog(const Schema *schema, const Tuple *base_tuple, const Tuple *target_tuple,
                            const UndoLog &log) -> UndoLog {
  const auto col_num = schema->GetColumnCount();
  auto modified_fields = log.modified_fields_;
  std::vector<std::optional<Value>> old_values(col_num);

  std::vector<Column> old_log_columns;
  old_log_columns.reserve(col_num);
  for (uint32_t i = 0, idx = 0; i < col_num; i++) {
    if (!log.modified_fields_[i]) {
      continue;
    }
    old_log_columns.push_back(schema->GetColumn(i));
    idx += 1;
  }

  Schema old_log_schema{old_log_columns};
  for (uint32_t i = 0, idx = 0; i < col_num; i++) {
    if (!log.modified_fields_[i]) {
      continue;
    }
    old_values[i] = log.tuple_.GetValue(&old_log_schema, idx);
    idx += 1;
  }

  if (target_tuple == nullptr) {
    if (base_tuple != nullptr) {
      for (uint32_t i = 0; i < col_num; i++) {
        if (modified_fields[i]) {
          continue;
        }
        modified_fields[i] = true;
        old_values[i] = base_tuple->GetValue(schema, i);
      }
    }
  } else if (base_tuple != nullptr) {
    for (uint32_t i = 0; i < col_num; i++) {
      if (modified_fields[i]) {
        continue;
      }
      auto base_val = base_tuple->GetValue(schema, i);
      auto target_val = target_tuple->GetValue(schema, i);
      if (!base_val.CompareExactlyEquals(target_val)) {
        modified_fields[i] = true;
        old_values[i] = base_val;
      }
    }
  }

  std::vector<Column> undo_columns;
  std::vector<Value> undo_values;
  undo_columns.reserve(col_num);
  undo_values.reserve(col_num);
  for (uint32_t i = 0; i < col_num; i++) {
    if (!modified_fields[i]) {
      continue;
    }
    BUSTUB_ENSURE(old_values[i].has_value(), "missing old value for modified undo field");
    undo_columns.push_back(schema->GetColumn(i));
    undo_values.push_back(*old_values[i]);
  }

  auto undo_schema = Schema{undo_columns};
  auto undo_tuple = Tuple{undo_values, &undo_schema};
  return UndoLog{log.is_deleted_, std::move(modified_fields), undo_tuple, log.ts_, log.prev_version_};
}

void TxnMgrDbg(const std::string &info, TransactionManager *txn_mgr, const TableInfo *table_info,
               TableHeap *table_heap) {
  // always use stderr for printing logs...
  fmt::println(stderr, "debug_hook: {}", info);

  fmt::println(
      stderr,
      "You see this line of text because you have not implemented `TxnMgrDbg`. You should do this once you have "
      "finished task 2. Implementing this helper function will save you a lot of time for debugging in later tasks.");

  // We recommend implementing this function as traversing the table heap and print the version chain. An example output
  // of our reference solution:
  //
  // debug_hook: before verify scan
  // RID=0/0 ts=txn8 tuple=(1, <NULL>, <NULL>)
  //   txn8@0 (2, _, _) ts=1
  // RID=0/1 ts=3 tuple=(3, <NULL>, <NULL>)
  //   txn5@0 <del> ts=2
  //   txn3@0 (4, <NULL>, <NULL>) ts=1
  // RID=0/2 ts=4 <del marker> tuple=(<NULL>, <NULL>, <NULL>)
  //   txn7@0 (5, <NULL>, <NULL>) ts=3
  // RID=0/3 ts=txn6 <del marker> tuple=(<NULL>, <NULL>, <NULL>)
  //   txn6@0 (6, <NULL>, <NULL>) ts=2
  //   txn3@1 (7, _, _) ts=1
}

}  // namespace bustub
