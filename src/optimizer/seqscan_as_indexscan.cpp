//===----------------------------------------------------------------------===//
//
//                         BusTub
//
// seqscan_as_indexscan.cpp
//
// Identification: src/optimizer/seqscan_as_indexscan.cpp
//
// Copyright (c) 2015-2025, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//

#include "optimizer/optimizer.h"

#include <memory>
#include <vector>

#include "execution/expressions/column_value_expression.h"
#include "execution/expressions/comparison_expression.h"
#include "execution/expressions/constant_value_expression.h"
#include "execution/expressions/logic_expression.h"
#include "execution/plans/index_scan_plan.h"
#include "execution/plans/seq_scan_plan.h"

namespace bustub {

namespace {

auto IsIndexedColumnExpr(const AbstractExpressionRef &expr, uint32_t col_idx) -> bool {
  const auto *col_expr = dynamic_cast<const ColumnValueExpression *>(expr.get());
  return col_expr != nullptr && col_expr->GetTupleIdx() == 0 && col_expr->GetColIdx() == col_idx;
}

auto ExtractPointKey(const AbstractExpressionRef &expr, uint32_t col_idx, AbstractExpressionRef *key_expr) -> bool {
  const auto *cmp_expr = dynamic_cast<const ComparisonExpression *>(expr.get());
  if (cmp_expr == nullptr || cmp_expr->comp_type_ != ComparisonType::Equal) {
    return false;
  }

  const auto &lhs = cmp_expr->GetChildAt(0);
  const auto &rhs = cmp_expr->GetChildAt(1);

  if (IsIndexedColumnExpr(lhs, col_idx) && dynamic_cast<const ConstantValueExpression *>(rhs.get()) != nullptr) {
    *key_expr = rhs;
    return true;
  }

  if (IsIndexedColumnExpr(rhs, col_idx) && dynamic_cast<const ConstantValueExpression *>(lhs.get()) != nullptr) {
    *key_expr = lhs;
    return true;
  }

  return false;
}

auto ExtractPointKeys(const AbstractExpressionRef &expr, uint32_t col_idx, std::vector<AbstractExpressionRef> *keys)
    -> bool {
  if (const auto *logic_expr = dynamic_cast<const LogicExpression *>(expr.get()); logic_expr != nullptr) {
    if (logic_expr->logic_type_ != LogicType::Or) {
      return false;
    }

    std::vector<AbstractExpressionRef> left_keys;
    std::vector<AbstractExpressionRef> right_keys;
    if (!ExtractPointKeys(logic_expr->GetChildAt(0), col_idx, &left_keys) ||
        !ExtractPointKeys(logic_expr->GetChildAt(1), col_idx, &right_keys)) {
      return false;
    }

    keys->reserve(keys->size() + left_keys.size() + right_keys.size());
    keys->insert(keys->end(), left_keys.begin(), left_keys.end());
    keys->insert(keys->end(), right_keys.begin(), right_keys.end());
    return true;
  }

  AbstractExpressionRef key_expr;
  if (!ExtractPointKey(expr, col_idx, &key_expr)) {
    return false;
  }
  keys->push_back(key_expr);
  return true;
}

}  // namespace

/**
 * @brief Optimizes seq scan as index scan if there's an index on a table
 */
auto Optimizer::OptimizeSeqScanAsIndexScan(const bustub::AbstractPlanNodeRef &plan) -> AbstractPlanNodeRef {
  std::vector<AbstractPlanNodeRef> children;
  for (const auto &child : plan->GetChildren()) {
    children.emplace_back(OptimizeSeqScanAsIndexScan(child));
  }
  auto optimized_plan = plan->CloneWithChildren(std::move(children));

  if (optimized_plan->GetType() != PlanType::SeqScan) {
    return optimized_plan;
  }

  const auto &seq_scan_plan = dynamic_cast<const SeqScanPlanNode &>(*optimized_plan);
  if (seq_scan_plan.filter_predicate_ == nullptr) {
    return optimized_plan;
  }

  const auto table_info = catalog_.GetTable(seq_scan_plan.GetTableOid());
  BUSTUB_ENSURE(table_info != nullptr, "seq scan table not found in optimizer");
  const auto indexes = catalog_.GetTableIndexes(table_info->name_);
  for (const auto &index_info : indexes) {
    const auto &key_attrs = index_info->index_->GetKeyAttrs();
    if (key_attrs.size() != 1) {
      continue;
    }

    std::vector<AbstractExpressionRef> pred_keys;
    if (ExtractPointKeys(seq_scan_plan.filter_predicate_, key_attrs[0], &pred_keys)) {
      return std::make_shared<IndexScanPlanNode>(seq_scan_plan.output_schema_, seq_scan_plan.table_oid_,
                                                 index_info->index_oid_, seq_scan_plan.filter_predicate_, pred_keys);
    }
  }

  return optimized_plan;
}

}  // namespace bustub
