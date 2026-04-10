//===----------------------------------------------------------------------===//
//
//                         BusTub
//
// external_merge_sort_executor.h
//
// Identification: src/include/execution/executors/external_merge_sort_executor.h
//
// Copyright (c) 2015-2025, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//

#pragma once

#include <cstddef>
#include <memory>
#include <utility>
#include <vector>
#include "common/config.h"
#include "common/macros.h"
#include "execution/execution_common.h"
#include "execution/executors/abstract_executor.h"
#include "execution/plans/sort_plan.h"
#include "storage/page/intermediate_result_page.h"
#include "storage/table/tuple.h"

namespace bustub {

/**
 * A data structure that holds the sorted tuples as a run during external merge sort.
 * Tuples might be stored in multiple pages, and tuples are ordered both within one page
 * and across pages.
 */
class MergeSortRun {
 public:
  MergeSortRun() = default;
  MergeSortRun(std::vector<page_id_t> pages, BufferPoolManager *bpm) : pages_(std::move(pages)), bpm_(bpm) {}

  auto GetPageCount() -> size_t { return pages_.size(); }

  /** Iterator for iterating on the sorted tuples in one run. */
  class Iterator {
    friend class MergeSortRun;

   public:
    Iterator() = default;

    /**
     * Advance the iterator to the next tuple. If the current sort page is exhausted, move to the
     * next sort page.
     */
    auto operator++() -> Iterator & {
      if (is_end_) {
        return *this;
      }

      tuple_idx_ += 1;
      while (page_idx_ < run_->pages_.size()) {
        auto page_guard = run_->bpm_->ReadPage(run_->pages_[page_idx_]);
        auto page = page_guard.As<IntermediateResultPage>();
        if (tuple_idx_ < page->GetTupleCount()) {
          return *this;
        }
        page_idx_ += 1;
        tuple_idx_ = 0;
      }

      is_end_ = true;
      return *this;
    }

    /**
     * Dereference the iterator to get the current tuple in the sorted run that the iterator is
     * pointing to.
     */
    auto operator*() -> Tuple {
      BUSTUB_ENSURE(!is_end_, "Cannot dereference end iterator");
      BUSTUB_ENSURE(page_idx_ < run_->pages_.size(), "Iterator page index out of range");
      auto page_guard = run_->bpm_->ReadPage(run_->pages_[page_idx_]);
      auto page = page_guard.As<IntermediateResultPage>();
      BUSTUB_ENSURE(tuple_idx_ < page->GetTupleCount(), "Iterator tuple index out of range");
      return page->GetTuple(tuple_idx_);
    }

    /**
     * Checks whether two iterators are pointing to the same tuple in the same sorted run.
     */
    auto operator==(const Iterator &other) const -> bool {
      return run_ == other.run_ && is_end_ == other.is_end_ && page_idx_ == other.page_idx_ &&
             tuple_idx_ == other.tuple_idx_;
    }

    /**
     * Checks whether two iterators are pointing to different tuples in a sorted run or iterating
     * on different sorted runs.
     */
    auto operator!=(const Iterator &other) const -> bool { return !(*this == other); }

   private:
    explicit Iterator(const MergeSortRun *run) : run_(run) {}

    Iterator(const MergeSortRun *run, size_t page_idx, uint32_t tuple_idx, bool is_end)
        : run_(run), page_idx_(page_idx), tuple_idx_(tuple_idx), is_end_(is_end) {}

    /** The sorted run that the iterator is iterating on. */
    [[maybe_unused]] const MergeSortRun *run_{nullptr};
    size_t page_idx_{0};
    uint32_t tuple_idx_{0};
    bool is_end_{true};
  };

  /**
   * Get an iterator pointing to the beginning of the sorted run, i.e. the first tuple.
   */
  auto Begin() -> Iterator {
    if (pages_.empty()) {
      return End();
    }

    for (size_t page_idx = 0; page_idx < pages_.size(); page_idx++) {
      auto page_guard = bpm_->ReadPage(pages_[page_idx]);
      auto page = page_guard.As<IntermediateResultPage>();
      if (page->GetTupleCount() > 0) {
        return Iterator(this, page_idx, 0, false);
      }
    }

    return End();
  }

  /**
   * Get an iterator pointing to the end of the sorted run, i.e. the position after the last tuple.
   */
  auto End() -> Iterator { return Iterator(this, pages_.size(), 0, true); }

 private:
  /** The page IDs of the sort pages that store the sorted tuples. */
  std::vector<page_id_t> pages_;
  /**
   * The buffer pool manager used to read sort pages. The buffer pool manager is responsible for
   * deleting the sort pages when they are no longer needed.
   */
  [[maybe_unused]] BufferPoolManager *bpm_;
};

/**
 * ExternalMergeSortExecutor executes an external merge sort.
 *
 * In Spring 2025, only 2-way external merge sort is required.
 */
template <size_t K>
class ExternalMergeSortExecutor : public AbstractExecutor {
 public:
  ExternalMergeSortExecutor(ExecutorContext *exec_ctx, const SortPlanNode *plan,
                            std::unique_ptr<AbstractExecutor> &&child_executor);

  void Init() override;

  auto Next(std::vector<bustub::Tuple> *tuple_batch, std::vector<bustub::RID> *rid_batch, size_t batch_size)
      -> bool override;

  /** @return The output schema for the external merge sort */
  auto GetOutputSchema() const -> const Schema & override { return plan_->OutputSchema(); }

 private:
  /** The sort plan node to be executed */
  const SortPlanNode *plan_;

  /** Child executor from which tuples are obtained. */
  std::unique_ptr<AbstractExecutor> child_executor_;

  /** Compares tuples based on the order-bys */
  TupleComparator cmp_;

  /** Materialized sorted tuples. */
  std::vector<Tuple> sorted_tuples_;

  /** Current output cursor. */
  size_t cursor_{0};
};

}  // namespace bustub
