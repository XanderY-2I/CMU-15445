//===----------------------------------------------------------------------===//
//
//                         BusTub
//
// b_plus_tree_leaf_page.cpp
//
// Identification: src/storage/page/b_plus_tree_leaf_page.cpp
//
// Copyright (c) 2015-2025, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//

#include <sstream>

#include "common/exception.h"
#include "common/rid.h"
#include "storage/page/b_plus_tree_leaf_page.h"

namespace bustub {

/*****************************************************************************
 * HELPER METHODS AND UTILITIES
 *****************************************************************************/

/**
 * @brief Init method after creating a new leaf page
 *
 * After creating a new leaf page from buffer pool, must call initialize method to set default values,
 * including set page type, set current size to zero, set page id/parent id, set
 * next page id and set max size.
 *
 * @param max_size Max size of the leaf node
 */
FULL_INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_LEAF_PAGE_TYPE::Init(int max_size) {
  SetPageType(IndexPageType::LEAF_PAGE);
  SetSize(0);
  SetMaxSize(max_size);
  next_page_id_ = INVALID_PAGE_ID;
  num_tombstones_ = 0;
}

/**
 * @brief Helper function for fetching tombstones of a page.
 * @return The last `NumTombs` keys with pending deletes in this page in order of recency (oldest at front).
 */
FULL_INDEX_TEMPLATE_ARGUMENTS
auto B_PLUS_TREE_LEAF_PAGE_TYPE::GetTombstones() const -> std::vector<KeyType> {
  std::vector<KeyType> tombs;
  tombs.reserve(num_tombstones_);
  for (size_t i = 0; i < num_tombstones_; i++) {
    if (tombstones_[i] < static_cast<size_t>(GetSize())) {
      tombs.push_back(key_array_[tombstones_[i]]);
    }
  }
  return tombs;
}

/**
 * Helper methods to set/get next page id
 */
FULL_INDEX_TEMPLATE_ARGUMENTS
auto B_PLUS_TREE_LEAF_PAGE_TYPE::GetNextPageId() const -> page_id_t { return next_page_id_; }

FULL_INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_LEAF_PAGE_TYPE::SetNextPageId(page_id_t next_page_id) {
  next_page_id_ = next_page_id;
}

/*
 * Helper method to find and return the key associated with input "index" (a.k.a
 * array offset)
 */
FULL_INDEX_TEMPLATE_ARGUMENTS
auto B_PLUS_TREE_LEAF_PAGE_TYPE::KeyAt(int index) const -> KeyType {
  BUSTUB_ASSERT(index >= 0 && index < GetSize(), "leaf key index out of range");
  return key_array_[index];
}

FULL_INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_LEAF_PAGE_TYPE::SetKeyAt(int index, const KeyType &key) {
  BUSTUB_ASSERT(index >= 0 && index < GetSize(), "leaf key index out of range");
  key_array_[index] = key;
}

FULL_INDEX_TEMPLATE_ARGUMENTS
auto B_PLUS_TREE_LEAF_PAGE_TYPE::ValueAt(int index) const -> ValueType {
  BUSTUB_ASSERT(index >= 0 && index < GetSize(), "leaf value index out of range");
  return rid_array_[index];
}

FULL_INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_LEAF_PAGE_TYPE::SetValueAt(int index, const ValueType &value) {
  BUSTUB_ASSERT(index >= 0 && index < GetSize(), "leaf value index out of range");
  rid_array_[index] = value;
}

FULL_INDEX_TEMPLATE_ARGUMENTS
auto B_PLUS_TREE_LEAF_PAGE_TYPE::LowerBound(const KeyType &key, const KeyComparator &comparator) const -> int {
  int l = 0;
  int r = GetSize();
  while (l < r) {
    int m = l + (r - l) / 2;
    if (comparator(key_array_[m], key) < 0) {
      l = m + 1;
    } else {
      r = m;
    }
  }
  return l;
}

FULL_INDEX_TEMPLATE_ARGUMENTS
auto B_PLUS_TREE_LEAF_PAGE_TYPE::IsTombstonedIndex(int index) const -> bool {
  for (size_t i = 0; i < num_tombstones_; i++) {
    if (tombstones_[i] == static_cast<size_t>(index)) {
      return true;
    }
  }
  return false;
}

FULL_INDEX_TEMPLATE_ARGUMENTS
auto B_PLUS_TREE_LEAF_PAGE_TYPE::ClearTombstoneAtIndex(int index) -> bool {
  for (size_t i = 0; i < num_tombstones_; i++) {
    if (tombstones_[i] == static_cast<size_t>(index)) {
      for (size_t j = i; j + 1 < num_tombstones_; j++) {
        tombstones_[j] = tombstones_[j + 1];
      }
      num_tombstones_--;
      return true;
    }
  }
  return false;
}

FULL_INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_LEAF_PAGE_TYPE::InsertAt(int index, const KeyType &key, const ValueType &value) {
  BUSTUB_ASSERT(index >= 0 && index <= GetSize(), "leaf insert index out of range");
  for (int i = GetSize(); i > index; i--) {
    key_array_[i] = key_array_[i - 1];
    rid_array_[i] = rid_array_[i - 1];
  }
  for (size_t i = 0; i < num_tombstones_; i++) {
    if (tombstones_[i] >= static_cast<size_t>(index)) {
      tombstones_[i]++;
    }
  }
  key_array_[index] = key;
  rid_array_[index] = value;
  ChangeSizeBy(1);
}

FULL_INDEX_TEMPLATE_ARGUMENTS
auto B_PLUS_TREE_LEAF_PAGE_TYPE::DeleteAt(int index) -> bool {
  BUSTUB_ASSERT(index >= 0 && index < GetSize(), "leaf delete index out of range");

  if constexpr (LEAF_PAGE_TOMB_CNT == 0) {
    for (int i = index; i + 1 < GetSize(); i++) {
      key_array_[i] = key_array_[i + 1];
      rid_array_[i] = rid_array_[i + 1];
    }
    for (size_t i = 0; i < num_tombstones_; i++) {
      if (tombstones_[i] > static_cast<size_t>(index)) {
        tombstones_[i]--;
      }
    }
    ChangeSizeBy(-1);
    return true;
  }

  auto physical_erase = [&](size_t erase_idx) {
    for (int i = static_cast<int>(erase_idx); i + 1 < GetSize(); i++) {
      key_array_[i] = key_array_[i + 1];
      rid_array_[i] = rid_array_[i + 1];
    }
    ChangeSizeBy(-1);
  };

  size_t delete_idx = static_cast<size_t>(index);
  if (num_tombstones_ == LEAF_PAGE_TOMB_CNT) {
    size_t oldest_idx = tombstones_[0];

    std::vector<size_t> remain;
    remain.reserve(num_tombstones_ - 1);
    for (size_t i = 1; i < num_tombstones_; i++) {
      size_t t = tombstones_[i];
      if (t > oldest_idx) {
        t--;
      }
      remain.push_back(t);
    }

    if (delete_idx > oldest_idx) {
      delete_idx--;
    }

    physical_erase(oldest_idx);
    num_tombstones_ = remain.size();
    for (size_t i = 0; i < remain.size(); i++) {
      tombstones_[i] = remain[i];
    }
  }

  tombstones_[num_tombstones_++] = delete_idx;
  return false;
}

FULL_INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_LEAF_PAGE_TYPE::ApplyAllTombstones() {
  while (num_tombstones_ > 0) {
    size_t idx = tombstones_[0];
    for (int i = static_cast<int>(idx); i + 1 < GetSize(); i++) {
      key_array_[i] = key_array_[i + 1];
      rid_array_[i] = rid_array_[i + 1];
    }
    ChangeSizeBy(-1);

    std::vector<size_t> remain;
    remain.reserve(num_tombstones_ - 1);
    for (size_t i = 1; i < num_tombstones_; i++) {
      size_t t = tombstones_[i];
      if (t > idx) {
        t--;
      }
      remain.push_back(t);
    }
    num_tombstones_ = remain.size();
    for (size_t i = 0; i < remain.size(); i++) {
      tombstones_[i] = remain[i];
    }
  }
}

FULL_INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_LEAF_PAGE_TYPE::AppendTombstonesFrom(const std::vector<size_t> &tomb_indexes) {
  if constexpr (LEAF_PAGE_TOMB_CNT == 0) {
    return;
  }
  for (auto idx : tomb_indexes) {
    if (num_tombstones_ == LEAF_PAGE_TOMB_CNT) {
      (void)DeleteAt(static_cast<int>(idx));
      continue;
    }
    tombstones_[num_tombstones_++] = idx;
  }
}

FULL_INDEX_TEMPLATE_ARGUMENTS
auto B_PLUS_TREE_LEAF_PAGE_TYPE::GetTombstoneIndexes() const -> std::vector<size_t> {
  std::vector<size_t> tombs;
  tombs.reserve(num_tombstones_);
  for (size_t i = 0; i < num_tombstones_; i++) {
    tombs.push_back(tombstones_[i]);
  }
  return tombs;
}

FULL_INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_LEAF_PAGE_TYPE::ResetTombstoneIndexes(const std::vector<size_t> &tomb_indexes) {
  if constexpr (LEAF_PAGE_TOMB_CNT == 0) {
    num_tombstones_ = 0;
    return;
  }
  num_tombstones_ = std::min(tomb_indexes.size(), static_cast<size_t>(LEAF_PAGE_TOMB_CNT));
  for (size_t i = 0; i < num_tombstones_; i++) {
    tombstones_[i] = tomb_indexes[i];
  }
}

template class BPlusTreeLeafPage<GenericKey<4>, RID, GenericComparator<4>>;

template class BPlusTreeLeafPage<GenericKey<8>, RID, GenericComparator<8>>;
template class BPlusTreeLeafPage<GenericKey<8>, RID, GenericComparator<8>, 3>;
template class BPlusTreeLeafPage<GenericKey<8>, RID, GenericComparator<8>, 2>;
template class BPlusTreeLeafPage<GenericKey<8>, RID, GenericComparator<8>, 1>;
template class BPlusTreeLeafPage<GenericKey<8>, RID, GenericComparator<8>, -1>;

template class BPlusTreeLeafPage<GenericKey<16>, RID, GenericComparator<16>>;

template class BPlusTreeLeafPage<GenericKey<32>, RID, GenericComparator<32>>;

template class BPlusTreeLeafPage<GenericKey<64>, RID, GenericComparator<64>>;
}  // namespace bustub
