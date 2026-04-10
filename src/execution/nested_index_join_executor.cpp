//===----------------------------------------------------------------------===//
//
//                         BusTub
//
// nested_index_join_executor.cpp
//
// Identification: src/execution/nested_index_join_executor.cpp
//
// Copyright (c) 2015-2025, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//

#include "execution/executors/nested_index_join_executor.h"
#include "common/macros.h"

#include "type/value_factory.h"

namespace bustub {

/**
 * Creates a new nested index join executor.
 * @param exec_ctx the context that the nested index join should be performed in
 * @param plan the nested index join plan to be executed
 * @param child_executor the outer table
 */
NestedIndexJoinExecutor::NestedIndexJoinExecutor(ExecutorContext *exec_ctx, const NestedIndexJoinPlanNode *plan,
                                                 std::unique_ptr<AbstractExecutor> &&child_executor)
    : AbstractExecutor(exec_ctx), plan_(plan), child_executor_(std::move(child_executor)) {
  if (plan->GetJoinType() != JoinType::LEFT && plan->GetJoinType() != JoinType::INNER) {
    // Note for Spring 2025: You ONLY need to implement left join and inner join.
    throw bustub::NotImplementedException(fmt::format("join type {} not supported", plan->GetJoinType()));
  }
  auto inner_table_info = exec_ctx_->GetCatalog()->GetTable(plan_->GetInnerTableOid());
  auto index_info = exec_ctx_->GetCatalog()->GetIndex(plan_->GetIndexOid());
  BUSTUB_ENSURE(inner_table_info != nullptr, "nested index join inner table does not exist");
  BUSTUB_ENSURE(index_info != nullptr, "nested index join index does not exist");

  inner_table_info_ = inner_table_info.get();
  index_info_ = index_info.get();
  tree_ = dynamic_cast<BPlusTreeIndexForTwoIntegerColumn *>(index_info_->index_.get());
  BUSTUB_ENSURE(tree_ != nullptr, "nested index join expects b+tree index");
}

void NestedIndexJoinExecutor::Init() {
  child_executor_->Init();
  output_tuples_.clear();
  output_pos_ = 0;

  const auto &outer_schema = child_executor_->GetOutputSchema();
  const auto &inner_schema = inner_table_info_->schema_;

  std::vector<Tuple> outer_tuples;
  std::vector<RID> outer_rids;
  while (child_executor_->Next(&outer_tuples, &outer_rids, BUSTUB_BATCH_SIZE)) {
    for (const auto &outer_tuple : outer_tuples) {
      auto key_val = plan_->KeyPredicate()->Evaluate(&outer_tuple, outer_schema);
      Tuple key{std::vector<Value>{key_val}, index_info_->index_->GetKeySchema()};

      std::vector<RID> match_rids;
      tree_->ScanKey(key, &match_rids, exec_ctx_->GetTransaction());

      bool matched = false;
      for (const auto &rid : match_rids) {
        auto [meta, inner_tuple] = inner_table_info_->table_->GetTuple(rid);
        if (meta.is_deleted_) {
          continue;
        }
        matched = true;

        std::vector<Value> values;
        values.reserve(outer_schema.GetColumnCount() + inner_schema.GetColumnCount());
        for (uint32_t i = 0; i < outer_schema.GetColumnCount(); i++) {
          values.push_back(outer_tuple.GetValue(&outer_schema, i));
        }
        for (uint32_t i = 0; i < inner_schema.GetColumnCount(); i++) {
          values.push_back(inner_tuple.GetValue(&inner_schema, i));
        }
        output_tuples_.emplace_back(values, &GetOutputSchema());
      }

      if (!matched && plan_->GetJoinType() == JoinType::LEFT) {
        std::vector<Value> values;
        values.reserve(outer_schema.GetColumnCount() + inner_schema.GetColumnCount());
        for (uint32_t i = 0; i < outer_schema.GetColumnCount(); i++) {
          values.push_back(outer_tuple.GetValue(&outer_schema, i));
        }
        for (uint32_t i = 0; i < inner_schema.GetColumnCount(); i++) {
          values.push_back(ValueFactory::GetNullValueByType(inner_schema.GetColumn(i).GetType()));
        }
        output_tuples_.emplace_back(values, &GetOutputSchema());
      }
    }
  }
}

auto NestedIndexJoinExecutor::Next(std::vector<bustub::Tuple> *tuple_batch, std::vector<bustub::RID> *rid_batch,
                                   size_t batch_size) -> bool {
  tuple_batch->clear();
  rid_batch->clear();

  while (output_pos_ < output_tuples_.size() && tuple_batch->size() < batch_size) {
    tuple_batch->push_back(output_tuples_[output_pos_++]);
    rid_batch->emplace_back(RID{});
  }
  return !tuple_batch->empty();
}

}  // namespace bustub
