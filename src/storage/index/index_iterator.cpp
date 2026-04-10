//===----------------------------------------------------------------------===//
//
//                         BusTub
//
// index_iterator.cpp
//
// Identification: src/storage/index/index_iterator.cpp
//
// Copyright (c) 2015-2025, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//

/**
 * index_iterator.cpp
 */
#include <cassert>

#include "storage/index/index_iterator.h"

namespace bustub {

/**
 * @note you can change the destructor/constructor method here
 * set your own input parameters
 */
FULL_INDEX_TEMPLATE_ARGUMENTS
INDEXITERATOR_TYPE::IndexIterator() = default;

FULL_INDEX_TEMPLATE_ARGUMENTS
INDEXITERATOR_TYPE::IndexIterator(std::shared_ptr<TracedBufferPoolManager> bpm, std::optional<ReadPageGuard> guard,
                                  int index)
    : bpm_(std::move(bpm)), guard_(std::move(guard)), index_(index) {
  SkipDeleted();
}

FULL_INDEX_TEMPLATE_ARGUMENTS
INDEXITERATOR_TYPE::~IndexIterator() = default;  // NOLINT

FULL_INDEX_TEMPLATE_ARGUMENTS
auto INDEXITERATOR_TYPE::IsEnd() -> bool { return !guard_.has_value(); }

FULL_INDEX_TEMPLATE_ARGUMENTS
auto INDEXITERATOR_TYPE::operator*() -> std::pair<const KeyType &, const ValueType &> {
  BUSTUB_ASSERT(guard_.has_value(), "cannot dereference end iterator");
  auto leaf = guard_->template As<B_PLUS_TREE_LEAF_PAGE_TYPE>();
  BUSTUB_ASSERT(index_ >= 0 && index_ < leaf->GetSize(), "iterator index out of range");
  key_cache_ = leaf->KeyAt(index_);
  value_cache_ = leaf->ValueAt(index_);
  return {key_cache_, value_cache_};
}

FULL_INDEX_TEMPLATE_ARGUMENTS
auto INDEXITERATOR_TYPE::operator++() -> INDEXITERATOR_TYPE & {
  if (!guard_.has_value()) {
    return *this;
  }
  index_++;
  SkipDeleted();
  return *this;
}

FULL_INDEX_TEMPLATE_ARGUMENTS
auto INDEXITERATOR_TYPE::operator==(const IndexIterator &itr) const -> bool {
  if (!guard_.has_value() && !itr.guard_.has_value()) {
    return true;
  }
  if (guard_.has_value() != itr.guard_.has_value()) {
    return false;
  }
  return guard_->GetPageId() == itr.guard_->GetPageId() && index_ == itr.index_;
}

FULL_INDEX_TEMPLATE_ARGUMENTS
auto INDEXITERATOR_TYPE::operator!=(const IndexIterator &itr) const -> bool { return !(*this == itr); }

FULL_INDEX_TEMPLATE_ARGUMENTS
auto INDEXITERATOR_TYPE::SkipDeleted() -> void {
  while (guard_.has_value()) {
    auto leaf = guard_->template As<B_PLUS_TREE_LEAF_PAGE_TYPE>();
    while (index_ < leaf->GetSize() && leaf->IsTombstonedIndex(index_)) {
      index_++;
    }
    if (index_ < leaf->GetSize()) {
      return;
    }
    auto next_pid = leaf->GetNextPageId();
    if (next_pid == INVALID_PAGE_ID) {
      guard_ = std::nullopt;
      index_ = 0;
      return;
    }
    guard_ = bpm_->ReadPage(next_pid);
    index_ = 0;
  }
}

template class IndexIterator<GenericKey<4>, RID, GenericComparator<4>>;

template class IndexIterator<GenericKey<8>, RID, GenericComparator<8>>;
template class IndexIterator<GenericKey<8>, RID, GenericComparator<8>, 3>;
template class IndexIterator<GenericKey<8>, RID, GenericComparator<8>, 2>;
template class IndexIterator<GenericKey<8>, RID, GenericComparator<8>, 1>;
template class IndexIterator<GenericKey<8>, RID, GenericComparator<8>, -1>;

template class IndexIterator<GenericKey<16>, RID, GenericComparator<16>>;

template class IndexIterator<GenericKey<32>, RID, GenericComparator<32>>;

template class IndexIterator<GenericKey<64>, RID, GenericComparator<64>>;

}  // namespace bustub
