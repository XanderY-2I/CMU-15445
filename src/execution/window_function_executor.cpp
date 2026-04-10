//===----------------------------------------------------------------------===//
//
//                         BusTub
//
// window_function_executor.cpp
//
// Identification: src/execution/window_function_executor.cpp
//
// Copyright (c) 2015-2025, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//

#include "execution/executors/window_function_executor.h"

#include <algorithm>
#include <unordered_map>
#include <utility>
#include <vector>

#include "common/util/hash_util.h"
#include "execution/plans/window_plan.h"
#include "storage/table/tuple.h"
#include "type/value_factory.h"

namespace bustub {

namespace {

struct ValueVecKey {
  std::vector<Value> vals_;

  auto operator==(const ValueVecKey &other) const -> bool {
    if (vals_.size() != other.vals_.size()) {
      return false;
    }
    for (size_t i = 0; i < vals_.size(); i++) {
      if (vals_[i].IsNull() && other.vals_[i].IsNull()) {
        continue;
      }
      if (vals_[i].CompareEquals(other.vals_[i]) != CmpBool::CmpTrue) {
        return false;
      }
    }
    return true;
  }
};

struct ValueVecKeyHash {
  auto operator()(const ValueVecKey &k) const -> size_t {
    size_t h = 0;
    for (const auto &v : k.vals_) {
      if (!v.IsNull()) {
        h = HashUtil::CombineHashes(h, HashUtil::HashValue(&v));
      }
    }
    return h;
  }
};

auto CompareValuesWithOrder(const Value &a, const Value &b, OrderByType order_type, OrderByNullType null_type) -> int {
  auto nulls_first = false;
  if (null_type == OrderByNullType::NULLS_FIRST) {
    nulls_first = true;
  } else if (null_type == OrderByNullType::NULLS_LAST) {
    nulls_first = false;
  } else {
    nulls_first = (order_type == OrderByType::ASC || order_type == OrderByType::DEFAULT);
  }

  if (a.IsNull() && b.IsNull()) {
    return 0;
  }
  if (a.IsNull()) {
    return nulls_first ? -1 : 1;
  }
  if (b.IsNull()) {
    return nulls_first ? 1 : -1;
  }

  if (a.CompareEquals(b) == CmpBool::CmpTrue) {
    return 0;
  }

  const auto asc = (order_type == OrderByType::ASC || order_type == OrderByType::DEFAULT);
  if (asc) {
    return a.CompareLessThan(b) == CmpBool::CmpTrue ? -1 : 1;
  }
  return a.CompareGreaterThan(b) == CmpBool::CmpTrue ? -1 : 1;
}

}  // namespace

/**
 * Construct a new WindowFunctionExecutor instance.
 * @param exec_ctx The executor context
 * @param plan The window aggregation plan to be executed
 */
WindowFunctionExecutor::WindowFunctionExecutor(ExecutorContext *exec_ctx, const WindowFunctionPlanNode *plan,
                                               std::unique_ptr<AbstractExecutor> &&child_executor)
    : AbstractExecutor(exec_ctx), plan_(plan), child_executor_(std::move(child_executor)) {}

/** Initialize the window aggregation */
void WindowFunctionExecutor::Init() {
  child_executor_->Init();
  output_tuples_.clear();
  output_pos_ = 0;

  const auto &child_schema = child_executor_->GetOutputSchema();
  std::vector<Tuple> input_tuples;
  std::vector<RID> input_rids;
  std::vector<Tuple> batch;
  std::vector<RID> batch_rids;
  while (child_executor_->Next(&batch, &batch_rids, BUSTUB_BATCH_SIZE)) {
    input_tuples.insert(input_tuples.end(), batch.begin(), batch.end());
  }

  std::unordered_map<uint32_t, std::vector<Value>> window_results;
  for (const auto &[col_idx, window_func] : plan_->window_functions_) {
    std::vector<Value> result(input_tuples.size(), ValueFactory::GetNullValueByType(TypeId::INTEGER));

    std::unordered_map<ValueVecKey, std::vector<size_t>, ValueVecKeyHash> partitions;
    for (size_t i = 0; i < input_tuples.size(); i++) {
      std::vector<Value> pvals;
      pvals.reserve(window_func.partition_by_.size());
      for (const auto &pexpr : window_func.partition_by_) {
        pvals.push_back(pexpr->Evaluate(&input_tuples[i], child_schema));
      }
      partitions[ValueVecKey{pvals}].push_back(i);
    }

    for (auto &[pkey, indices] : partitions) {
      (void)pkey;

      if (!window_func.order_by_.empty()) {
        std::sort(indices.begin(), indices.end(), [&](size_t a, size_t b) {
          for (const auto &[order_type, null_type, expr] : window_func.order_by_) {
            auto av = expr->Evaluate(&input_tuples[a], child_schema);
            auto bv = expr->Evaluate(&input_tuples[b], child_schema);
            int cmp = CompareValuesWithOrder(av, bv, order_type, null_type);
            if (cmp < 0) {
              return true;
            }
            if (cmp > 0) {
              return false;
            }
          }
          return a < b;
        });
      }

      if (window_func.type_ == WindowFunctionType::Rank) {
        int64_t rank = 1;
        for (size_t pos = 0; pos < indices.size(); pos++) {
          if (pos > 0) {
            bool equal_prev = true;
            for (const auto &[order_type, null_type, expr] : window_func.order_by_) {
              auto pv = expr->Evaluate(&input_tuples[indices[pos - 1]], child_schema);
              auto cv = expr->Evaluate(&input_tuples[indices[pos]], child_schema);
              if (CompareValuesWithOrder(pv, cv, order_type, null_type) != 0) {
                equal_prev = false;
                break;
              }
            }
            if (!equal_prev) {
              rank = static_cast<int64_t>(pos + 1);
            }
          }
          result[indices[pos]] = ValueFactory::GetIntegerValue(static_cast<int32_t>(rank));
        }
        continue;
      }

      auto combine = [&](Value *agg, const Value &input) {
        switch (window_func.type_) {
          case WindowFunctionType::CountStarAggregate:
            *agg = agg->Add(ValueFactory::GetIntegerValue(1));
            break;
          case WindowFunctionType::CountAggregate:
            if (!input.IsNull()) {
              if (agg->IsNull()) {
                *agg = ValueFactory::GetIntegerValue(1);
              } else {
                *agg = agg->Add(ValueFactory::GetIntegerValue(1));
              }
            }
            break;
          case WindowFunctionType::SumAggregate:
            if (!input.IsNull()) {
              if (agg->IsNull()) {
                *agg = input;
              } else {
                *agg = agg->Add(input);
              }
            }
            break;
          case WindowFunctionType::MinAggregate:
            if (!input.IsNull() && (agg->IsNull() || input.CompareLessThan(*agg) == CmpBool::CmpTrue)) {
              *agg = input;
            }
            break;
          case WindowFunctionType::MaxAggregate:
            if (!input.IsNull() && (agg->IsNull() || input.CompareGreaterThan(*agg) == CmpBool::CmpTrue)) {
              *agg = input;
            }
            break;
          case WindowFunctionType::Rank:
            break;
        }
      };

      auto initial = [&]() -> Value {
        if (window_func.type_ == WindowFunctionType::CountStarAggregate) {
          return ValueFactory::GetIntegerValue(0);
        }
        return ValueFactory::GetNullValueByType(TypeId::INTEGER);
      };

      if (window_func.order_by_.empty()) {
        auto agg = initial();
        for (auto idx : indices) {
          auto v = window_func.function_->Evaluate(&input_tuples[idx], child_schema);
          combine(&agg, v);
        }
        for (auto idx : indices) {
          result[idx] = agg;
        }
      } else {
        auto agg = initial();
        for (auto idx : indices) {
          auto v = window_func.function_->Evaluate(&input_tuples[idx], child_schema);
          combine(&agg, v);
          result[idx] = agg;
        }
      }
    }

    window_results[col_idx] = std::move(result);
  }

  std::vector<size_t> output_order(input_tuples.size());
  for (size_t i = 0; i < output_order.size(); i++) {
    output_order[i] = i;
  }

  const WindowFunctionPlanNode::WindowFunction *output_order_window = nullptr;
  for (uint32_t col = 0; col < plan_->columns_.size(); col++) {
    auto it = plan_->window_functions_.find(col);
    if (it != plan_->window_functions_.end() && !it->second.order_by_.empty()) {
      output_order_window = &it->second;
      break;
    }
  }

  if (output_order_window != nullptr) {
    std::sort(output_order.begin(), output_order.end(), [&](size_t a, size_t b) {
      for (const auto &pexpr : output_order_window->partition_by_) {
        auto av = pexpr->Evaluate(&input_tuples[a], child_schema);
        auto bv = pexpr->Evaluate(&input_tuples[b], child_schema);
        int cmp = CompareValuesWithOrder(av, bv, OrderByType::ASC, OrderByNullType::DEFAULT);
        if (cmp < 0) {
          return true;
        }
        if (cmp > 0) {
          return false;
        }
      }

      for (const auto &[order_type, null_type, expr] : output_order_window->order_by_) {
        auto av = expr->Evaluate(&input_tuples[a], child_schema);
        auto bv = expr->Evaluate(&input_tuples[b], child_schema);
        int cmp = CompareValuesWithOrder(av, bv, order_type, null_type);
        if (cmp < 0) {
          return true;
        }
        if (cmp > 0) {
          return false;
        }
      }
      return a < b;
    });
  }

  output_tuples_.reserve(input_tuples.size());
  for (auto row : output_order) {
    std::vector<Value> values;
    values.reserve(plan_->columns_.size());
    for (uint32_t col = 0; col < plan_->columns_.size(); col++) {
      auto win_it = plan_->window_functions_.find(col);
      if (win_it != plan_->window_functions_.end()) {
        values.push_back(window_results[col][row]);
      } else {
        values.push_back(plan_->columns_[col]->Evaluate(&input_tuples[row], child_schema));
      }
    }
    output_tuples_.emplace_back(values, &GetOutputSchema());
  }
}

/**
 * Yield the next tuple batch from the window aggregation.
 * @param[out] tuple_batch The next tuple batch produced by the window aggregation
 * @param[out] rid_batch The next tuple RID batch produced by the window aggregation
 * @param batch_size The number of tuples to be included in the batch (default: BUSTUB_BATCH_SIZE)
 * @return `true` if a tuple was produced, `false` if there are no more tuples
 */
auto WindowFunctionExecutor::Next(std::vector<bustub::Tuple> *tuple_batch, std::vector<bustub::RID> *rid_batch,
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
