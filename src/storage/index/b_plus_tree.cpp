//===----------------------------------------------------------------------===//
//
//                         BusTub
//
// b_plus_tree.cpp
//
// Identification: src/storage/index/b_plus_tree.cpp
//
// Copyright (c) 2015-2025, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//

#include "storage/index/b_plus_tree.h"

#include <shared_mutex>

#include "buffer/traced_buffer_pool_manager.h"
#include "storage/index/b_plus_tree_debug.h"

namespace bustub {

namespace {

auto ReadRootPageId(TracedBufferPoolManager *bpm, page_id_t header_page_id) -> page_id_t {
  auto header_guard = bpm->ReadPage(header_page_id);
  return header_guard.As<BPlusTreeHeaderPage>()->root_page_id_;
}

void WriteRootPageId(TracedBufferPoolManager *bpm, page_id_t header_page_id, page_id_t root_page_id) {
  auto header_guard = bpm->WritePage(header_page_id);
  header_guard.AsMut<BPlusTreeHeaderPage>()->root_page_id_ = root_page_id;
}

}  // namespace

FULL_INDEX_TEMPLATE_ARGUMENTS
BPLUSTREE_TYPE::BPlusTree(std::string name, page_id_t header_page_id, BufferPoolManager *buffer_pool_manager,
                          const KeyComparator &comparator, int leaf_max_size, int internal_max_size)
    : bpm_(std::make_shared<TracedBufferPoolManager>(buffer_pool_manager)),
      index_name_(std::move(name)),
      comparator_(std::move(comparator)),
      leaf_max_size_(leaf_max_size),
      internal_max_size_(internal_max_size),
      header_page_id_(header_page_id),
      live_key_count_(0) {
  WritePageGuard guard = bpm_->WritePage(header_page_id_);
  auto root_page = guard.AsMut<BPlusTreeHeaderPage>();
  root_page->root_page_id_ = INVALID_PAGE_ID;
}

/**
 * @brief Helper function to decide whether current b+tree is empty
 * @return Returns true if this B+ tree has no keys and values.
 */
FULL_INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::IsEmpty() const -> bool {
  std::shared_lock<std::shared_mutex> lock(tree_latch_);
  return ReadRootPageId(bpm_.get(), header_page_id_) == INVALID_PAGE_ID;
}

/*****************************************************************************
 * SEARCH
 *****************************************************************************/
/**
 * @brief Return the only value that associated with input key
 *
 * This method is used for point query
 *
 * @param key input key
 * @param[out] result vector that stores the only value that associated with input key, if the value exists
 * @return : true means key exists
 */
FULL_INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::GetValue(const KeyType &key, std::vector<ValueType> *result) -> bool {
  std::shared_lock<std::shared_mutex> lock(tree_latch_);
  result->clear();

  page_id_t root_id = ReadRootPageId(bpm_.get(), header_page_id_);
  if (root_id == INVALID_PAGE_ID) {
    return false;
  }

  page_id_t cur = root_id;
  while (true) {
    auto guard = bpm_->ReadPage(cur);
    auto page = guard.As<BPlusTreePage>();
    if (page->IsLeafPage()) {
      auto leaf = guard.As<LeafPage>();
      int idx = leaf->LowerBound(key, comparator_);
      if (idx < leaf->GetSize() && comparator_(leaf->KeyAt(idx), key) == 0 && !leaf->IsTombstonedIndex(idx)) {
        result->push_back(leaf->ValueAt(idx));
        return true;
      }
      return false;
    }

    auto internal = guard.As<InternalPage>();
    int child_idx = internal->UpperBound(key, comparator_) - 1;
    if (child_idx < 0) {
      child_idx = 0;
    }
    cur = internal->ValueAt(child_idx);
  }
}

/*****************************************************************************
 * INSERTION
 *****************************************************************************/
/**
 * @brief Insert constant key & value pair into b+ tree
 *
 * if current tree is empty, start new tree, update root page id and insert
 * entry; otherwise, insert into leaf page.
 *
 * @param key the key to insert
 * @param value the value associated with key
 * @return: since we only support unique key, if user try to insert duplicate
 * keys return false; otherwise, return true.
 */
FULL_INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::Insert(const KeyType &key, const ValueType &value) -> bool {
  std::unique_lock<std::shared_mutex> lock(tree_latch_);

  page_id_t root_id = ReadRootPageId(bpm_.get(), header_page_id_);
  if (root_id == INVALID_PAGE_ID) {
    page_id_t new_leaf_pid = bpm_->NewPage();
    auto new_leaf_guard = bpm_->WritePage(new_leaf_pid);
    auto new_leaf = new_leaf_guard.AsMut<LeafPage>();
    new_leaf->Init(leaf_max_size_);
    new_leaf->InsertAt(0, key, value);
    live_key_count_ = 1;
    WriteRootPageId(bpm_.get(), header_page_id_, new_leaf_pid);
    return true;
  }

  // Optimistic fast path: descend with read guards and only write the target leaf when
  // this insert can be completed in-place without split and without changing subtree min key.
  {
    page_id_t cur_read = root_id;
    std::optional<ReadPageGuard> leaf_read_guard = std::nullopt;
    while (true) {
      auto guard = bpm_->ReadPage(cur_read);
      auto *page = guard.As<BPlusTreePage>();
      if (page->IsLeafPage()) {
        leaf_read_guard = std::move(guard);
        break;
      }
      auto *internal = guard.As<InternalPage>();
      int child_idx = internal->UpperBound(key, comparator_) - 1;
      if (child_idx < 0) {
        child_idx = 0;
      }
      cur_read = internal->ValueAt(child_idx);
    }

    auto *leaf_read = leaf_read_guard->As<LeafPage>();
    int read_insert_idx = leaf_read->LowerBound(key, comparator_);
    bool duplicate_exists =
        (read_insert_idx < leaf_read->GetSize() && comparator_(leaf_read->KeyAt(read_insert_idx), key) == 0);

    if (duplicate_exists && !leaf_read->IsTombstonedIndex(read_insert_idx)) {
      return false;
    }

    // Conservatively require insert_idx > 0 so no ancestor separator update is needed.
    if (leaf_read->GetSize() < leaf_read->GetMaxSize() && read_insert_idx > 0) {
      page_id_t leaf_pid = cur_read;
      leaf_read_guard->Drop();

      auto leaf_write_guard = bpm_->WritePage(leaf_pid);
      auto *leaf_write = leaf_write_guard.AsMut<LeafPage>();
      int write_insert_idx = leaf_write->LowerBound(key, comparator_);
      bool write_duplicate_exists =
          (write_insert_idx < leaf_write->GetSize() && comparator_(leaf_write->KeyAt(write_insert_idx), key) == 0);

      if (write_duplicate_exists) {
        if (!leaf_write->IsTombstonedIndex(write_insert_idx)) {
          return false;
        }
        leaf_write->SetValueAt(write_insert_idx, value);
        leaf_write->ClearTombstoneAtIndex(write_insert_idx);
        live_key_count_++;
        return true;
      }

      if (leaf_write->GetSize() < leaf_write->GetMaxSize() && write_insert_idx > 0) {
        leaf_write->InsertAt(write_insert_idx, key, value);
        live_key_count_++;
        return true;
      }
    }
  }

  std::vector<WritePageGuard> path;
  page_id_t cur = root_id;
  while (true) {
    auto guard = bpm_->WritePage(cur);
    auto page = guard.AsMut<BPlusTreePage>();
    path.push_back(std::move(guard));
    if (page->IsLeafPage()) {
      break;
    }

    auto internal = path.back().AsMut<InternalPage>();
    int child_idx = internal->UpperBound(key, comparator_) - 1;
    if (child_idx < 0) {
      child_idx = 0;
    }
    cur = internal->ValueAt(child_idx);
  }

  auto *leaf = path.back().AsMut<LeafPage>();
  int insert_idx = leaf->LowerBound(key, comparator_);
  if (insert_idx < leaf->GetSize() && comparator_(leaf->KeyAt(insert_idx), key) == 0) {
    if (!leaf->IsTombstonedIndex(insert_idx)) {
      return false;
    }
    leaf->SetValueAt(insert_idx, value);
    leaf->ClearTombstoneAtIndex(insert_idx);
    live_key_count_++;
    return true;
  }

  page_id_t left_pid = path.back().GetPageId();
  KeyType promote_key;
  page_id_t right_pid = INVALID_PAGE_ID;

  if (leaf->GetSize() < leaf->GetMaxSize()) {
    leaf->InsertAt(insert_idx, key, value);
    live_key_count_++;

    // If the minimum key of this subtree changed, update the first ancestor where this node is not the leftmost child.
    if (insert_idx == 0 && path.size() > 1) {
      KeyType new_min = leaf->KeyAt(0);
      page_id_t child_pid = path.back().GetPageId();
      for (int p = static_cast<int>(path.size()) - 2; p >= 0; p--) {
        auto *parent = path[p].AsMut<InternalPage>();
        int child_idx = parent->ValueIndex(child_pid);
        BUSTUB_ASSERT(child_idx >= 0, "child must exist in parent");
        if (child_idx > 0) {
          parent->SetKeyAt(child_idx, new_min);
          break;
        }
        child_pid = path[p].GetPageId();
      }
    }
    return true;
  }

  {
    auto *left_leaf = path.back().AsMut<LeafPage>();
    int old_size = left_leaf->GetSize();
    int split = old_size / 2;

    std::vector<size_t> left_tombs;
    std::vector<size_t> right_tombs;
    for (auto t : left_leaf->GetTombstoneIndexes()) {
      if (t < static_cast<size_t>(split)) {
        left_tombs.push_back(t);
      } else {
        right_tombs.push_back(t - static_cast<size_t>(split));
      }
    }

    right_pid = bpm_->NewPage();
    auto right_guard = bpm_->WritePage(right_pid);
    auto *right_leaf = right_guard.AsMut<LeafPage>();
    right_leaf->Init(leaf_max_size_);
    right_leaf->SetNextPageId(left_leaf->GetNextPageId());

    for (int i = split; i < old_size; i++) {
      right_leaf->InsertAt(right_leaf->GetSize(), left_leaf->KeyAt(i), left_leaf->ValueAt(i));
    }

    left_leaf->SetSize(split);
    left_leaf->SetNextPageId(right_pid);
    left_leaf->ResetTombstoneIndexes(left_tombs);
    right_leaf->ResetTombstoneIndexes(right_tombs);

    if (comparator_(key, right_leaf->KeyAt(0)) >= 0) {
      int right_insert = right_leaf->LowerBound(key, comparator_);
      right_leaf->InsertAt(right_insert, key, value);
    } else {
      int left_insert = left_leaf->LowerBound(key, comparator_);
      left_leaf->InsertAt(left_insert, key, value);

      if (left_insert == 0 && path.size() > 1) {
        KeyType new_min = left_leaf->KeyAt(0);
        page_id_t child_pid = path.back().GetPageId();
        for (int p = static_cast<int>(path.size()) - 2; p >= 0; p--) {
          auto *parent = path[p].AsMut<InternalPage>();
          int child_idx = parent->ValueIndex(child_pid);
          BUSTUB_ASSERT(child_idx >= 0, "child must exist in parent");
          if (child_idx > 0) {
            parent->SetKeyAt(child_idx, new_min);
            break;
          }
          child_pid = path[p].GetPageId();
        }
      }
    }

    live_key_count_++;

    promote_key = right_leaf->KeyAt(0);
  }

  int level = static_cast<int>(path.size()) - 2;
  while (true) {
    if (level < 0) {
      page_id_t new_root_pid = bpm_->NewPage();
      auto new_root_guard = bpm_->WritePage(new_root_pid);
      auto *new_root = new_root_guard.AsMut<InternalPage>();
      new_root->Init(internal_max_size_);
      new_root->SetSize(2);
      new_root->SetValueAt(0, left_pid);
      new_root->SetKeyAt(1, promote_key);
      new_root->SetValueAt(1, right_pid);
      WriteRootPageId(bpm_.get(), header_page_id_, new_root_pid);
      return true;
    }

    auto *parent = path[level].AsMut<InternalPage>();
    int left_idx = parent->ValueIndex(left_pid);
    BUSTUB_ASSERT(left_idx >= 0, "left child must exist in parent");
    parent->InsertAt(left_idx + 1, promote_key, right_pid);

    if (parent->GetSize() <= parent->GetMaxSize()) {
      return true;
    }

    int old_size = parent->GetSize();
    int mid = old_size / 2;
    KeyType up_key = parent->KeyAt(mid);

    page_id_t new_internal_pid = bpm_->NewPage();
    auto new_internal_guard = bpm_->WritePage(new_internal_pid);
    auto *new_internal = new_internal_guard.AsMut<InternalPage>();
    new_internal->Init(internal_max_size_);

    int right_size = old_size - mid;
    new_internal->SetSize(right_size);
    for (int i = 0; i < right_size; i++) {
      new_internal->SetValueAt(i, parent->ValueAt(mid + i));
      if (i > 0) {
        new_internal->SetKeyAt(i, parent->KeyAt(mid + i));
      }
    }

    parent->SetSize(mid);

    left_pid = path[level].GetPageId();
    promote_key = up_key;
    right_pid = new_internal_pid;
    level--;
  }
}

/*****************************************************************************
 * REMOVE
 *****************************************************************************/
/**
 * @brief Delete key & value pair associated with input key
 * If current tree is empty, return immediately.
 * If not, User needs to first find the right leaf page as deletion target, then
 * delete entry from leaf page. Remember to deal with redistribute or merge if
 * necessary.
 *
 * @param key input key
 */
FULL_INDEX_TEMPLATE_ARGUMENTS
void BPLUSTREE_TYPE::Remove(const KeyType &key) {
  std::unique_lock<std::shared_mutex> lock(tree_latch_);
  bool removed = false;

  page_id_t root_id = ReadRootPageId(bpm_.get(), header_page_id_);
  if (root_id == INVALID_PAGE_ID) {
    return;
  }

  // Optimistic fast path: read-descent and leaf-only write when deletion is
  // in-place (no underflow/rebalance) and does not need ancestor separator updates.
  {
    page_id_t cur_read = root_id;
    std::optional<ReadPageGuard> leaf_read_guard = std::nullopt;
    while (true) {
      auto guard = bpm_->ReadPage(cur_read);
      auto *page = guard.As<BPlusTreePage>();
      if (page->IsLeafPage()) {
        leaf_read_guard = std::move(guard);
        break;
      }
      auto *internal = guard.As<InternalPage>();
      int child_idx = internal->UpperBound(key, comparator_) - 1;
      if (child_idx < 0) {
        child_idx = 0;
      }
      cur_read = internal->ValueAt(child_idx);
    }

    auto *leaf_read = leaf_read_guard->As<LeafPage>();
    int read_idx = leaf_read->LowerBound(key, comparator_);
    bool read_found = (read_idx < leaf_read->GetSize() && comparator_(leaf_read->KeyAt(read_idx), key) == 0 &&
                       !leaf_read->IsTombstonedIndex(read_idx));

    if (read_found && leaf_read->GetSize() > leaf_read->GetMinSize()) {
      page_id_t leaf_pid = cur_read;
      leaf_read_guard->Drop();

      auto leaf_write_guard = bpm_->WritePage(leaf_pid);
      auto *leaf_write = leaf_write_guard.AsMut<LeafPage>();
      int write_idx = leaf_write->LowerBound(key, comparator_);
      bool write_found = (write_idx < leaf_write->GetSize() && comparator_(leaf_write->KeyAt(write_idx), key) == 0 &&
                          !leaf_write->IsTombstonedIndex(write_idx));

      if (write_found && leaf_write->GetSize() > leaf_write->GetMinSize()) {
        if constexpr (NumTombs == 0) {
          (void)leaf_write->DeleteAt(write_idx);
          if (live_key_count_ > 0) {
            live_key_count_--;
          }
        } else {
          removed = leaf_write->DeleteAt(write_idx);
          if (live_key_count_ > 0) {
            live_key_count_--;
          }
        }
        return;
      }
    }
  }

  std::vector<WritePageGuard> path;
  page_id_t cur = root_id;
  while (true) {
    auto guard = bpm_->WritePage(cur);
    auto page = guard.AsMut<BPlusTreePage>();
    path.push_back(std::move(guard));
    if (page->IsLeafPage()) {
      break;
    }
    auto *internal = path.back().AsMut<InternalPage>();
    int child_idx = internal->UpperBound(key, comparator_) - 1;
    if (child_idx < 0) {
      child_idx = 0;
    }
    cur = internal->ValueAt(child_idx);
  }

  auto *leaf = path.back().AsMut<LeafPage>();
  int idx = leaf->LowerBound(key, comparator_);
  if (idx >= leaf->GetSize() || comparator_(leaf->KeyAt(idx), key) != 0 || leaf->IsTombstonedIndex(idx)) {
    if constexpr (NumTombs == 0) {
      for (auto &guard : path) {
        guard.Drop();
      }
      return;
    }

    for (auto &guard : path) {
      guard.Drop();
    }
    return;
  }

  if constexpr (NumTombs == 0) {
    (void)leaf->DeleteAt(idx);
    if (live_key_count_ > 0) {
      live_key_count_--;
    }

    if (idx == 0 && path.size() > 1) {
      std::optional<KeyType> new_min = std::nullopt;
      if (leaf->GetSize() > 0) {
        new_min = leaf->KeyAt(0);
      } else {
        page_id_t next_pid = leaf->GetNextPageId();
        if (next_pid != INVALID_PAGE_ID) {
          auto next_guard = bpm_->ReadPage(next_pid);
          auto *next_leaf = next_guard.As<LeafPage>();
          if (next_leaf->GetSize() > 0) {
            new_min = next_leaf->KeyAt(0);
          }
        }
      }

      if (new_min.has_value()) {
        page_id_t child_pid = path.back().GetPageId();
        for (int p = static_cast<int>(path.size()) - 2; p >= 0; p--) {
          auto *parent = path[p].AsMut<InternalPage>();
          int child_idx = parent->ValueIndex(child_pid);
          BUSTUB_ASSERT(child_idx >= 0, "child must exist in parent");
          if (child_idx > 0) {
            parent->SetKeyAt(child_idx, new_min.value());
            break;
          }
          child_pid = path[p].GetPageId();
        }
      }
    }

    for (auto &guard : path) {
      guard.Drop();
    }

    if (live_key_count_ == 0) {
      WriteRootPageId(bpm_.get(), header_page_id_, INVALID_PAGE_ID);
    }
    return;
  }

  (void)leaf->DeleteAt(idx);
  removed = true;
  if (live_key_count_ > 0) {
    live_key_count_--;
  }

  if (idx == 0 && leaf->GetSize() > 0 && path.size() > 1) {
    KeyType new_min = leaf->KeyAt(0);
    page_id_t child_pid = path.back().GetPageId();
    for (int p = static_cast<int>(path.size()) - 2; p >= 0; p--) {
      auto *parent = path[p].AsMut<InternalPage>();
      int child_idx = parent->ValueIndex(child_pid);
      BUSTUB_ASSERT(child_idx >= 0, "child must exist in parent");
      if (child_idx > 0) {
        parent->SetKeyAt(child_idx, new_min);
        break;
      }
      child_pid = path[p].GetPageId();
    }
  }

  auto update_parent_key = [&](int child_level, int child_idx_in_parent, const KeyType &new_key) {
    if (child_level <= 0) {
      return;
    }
    page_id_t child_pid = path[child_level].GetPageId();
    for (int p = child_level - 1; p >= 0; p--) {
      auto *parent = path[p].AsMut<InternalPage>();
      int idx_in_parent = parent->ValueIndex(child_pid);
      BUSTUB_ASSERT(idx_in_parent >= 0, "child must exist in parent");
      if (idx_in_parent > 0) {
        parent->SetKeyAt(idx_in_parent, new_key);
        break;
      }
      child_pid = path[p].GetPageId();
    }
  };

  auto shrink_root_if_needed = [&]() {
    while (true) {
      page_id_t root_id = ReadRootPageId(bpm_.get(), header_page_id_);
      if (root_id == INVALID_PAGE_ID) {
        return;
      }

      auto root_guard = bpm_->WritePage(root_id);
      auto *node = root_guard.AsMut<BPlusTreePage>();
      if (node->IsLeafPage()) {
        auto *root_leaf = root_guard.AsMut<LeafPage>();
        if (root_leaf->GetSize() == 0) {
          root_guard.Drop();
          WriteRootPageId(bpm_.get(), header_page_id_, INVALID_PAGE_ID);
          bpm_->DeletePage(root_id);
        }
        return;
      }

      auto *root_internal = root_guard.AsMut<InternalPage>();
      if (root_internal->GetSize() > 1) {
        return;
      }

      page_id_t new_root = root_internal->ValueAt(0);
      root_guard.Drop();
      bpm_->DeletePage(root_id);
      WriteRootPageId(bpm_.get(), header_page_id_, new_root);
    }
  };

  int level = static_cast<int>(path.size()) - 1;
  while (level > 0) {
    auto *node = path[level].AsMut<BPlusTreePage>();
    if (node->IsLeafPage()) {
      auto *leaf_node = path[level].AsMut<LeafPage>();
      int leaf_capacity = std::min(leaf_node->GetMaxSize(), static_cast<int>(LEAF_PAGE_SLOT_CNT));
      int leaf_min_size = std::max(1, leaf_capacity / 2);
      if (leaf_node->GetSize() >= leaf_min_size) {
        break;
      }
    } else if (node->GetSize() >= node->GetMinSize()) {
      break;
    }

    auto *parent = path[level - 1].AsMut<InternalPage>();
    int node_idx = parent->ValueIndex(path[level].GetPageId());
    BUSTUB_ASSERT(node_idx >= 0, "child must exist in parent");

    int left_idx = node_idx - 1;
    int right_idx = node_idx + 1;

    // No sibling exists (typically parent is a single-child root); defer to root-shrink logic.
    if (left_idx < 0 && right_idx >= parent->GetSize()) {
      break;
    }

    if (node->IsLeafPage()) {
      auto *cur_leaf = path[level].AsMut<LeafPage>();
      int cur_capacity = std::min(cur_leaf->GetMaxSize(), static_cast<int>(LEAF_PAGE_SLOT_CNT));
      bool borrowed = false;

      // Try borrow from left sibling.
      if (left_idx >= 0) {
        auto left_guard = bpm_->WritePage(parent->ValueAt(left_idx));
        auto *left_leaf = left_guard.template AsMut<LeafPage>();
        if (left_leaf->GetSize() > left_leaf->GetMinSize() && cur_leaf->GetSize() < cur_capacity) {
          int moved_idx = left_leaf->GetSize() - 1;
          auto moved_key = left_leaf->KeyAt(moved_idx);
          auto moved_val = left_leaf->ValueAt(moved_idx);
          bool moved_tomb = left_leaf->IsTombstonedIndex(moved_idx);

          auto left_tombs = left_leaf->GetTombstoneIndexes();
          std::vector<size_t> new_left_tombs;
          new_left_tombs.reserve(left_tombs.size());
          for (auto t : left_tombs) {
            if (t != static_cast<size_t>(moved_idx)) {
              new_left_tombs.push_back(t);
            }
          }

          left_leaf->SetSize(left_leaf->GetSize() - 1);
          left_leaf->ResetTombstoneIndexes(new_left_tombs);

          cur_leaf->InsertAt(0, moved_key, moved_val);
          if (moved_tomb) {
            cur_leaf->AppendTombstonesFrom({0});
          }
          update_parent_key(level, node_idx, cur_leaf->KeyAt(0));
          borrowed = true;
        }
      }

      if (borrowed && cur_leaf->GetSize() >= cur_leaf->GetMinSize()) {
        break;
      }

      // Try borrow from right sibling.
      if (right_idx < parent->GetSize()) {
        auto right_guard = bpm_->WritePage(parent->ValueAt(right_idx));
        auto *right_leaf = right_guard.template AsMut<LeafPage>();
        if (right_leaf->GetSize() > right_leaf->GetMinSize() && cur_leaf->GetSize() < cur_capacity) {
          auto moved_key = right_leaf->KeyAt(0);
          auto moved_val = right_leaf->ValueAt(0);
          bool moved_tomb = right_leaf->IsTombstonedIndex(0);

          auto right_tombs = right_leaf->GetTombstoneIndexes();
          std::vector<size_t> new_right_tombs;
          new_right_tombs.reserve(right_tombs.size());
          for (auto t : right_tombs) {
            if (t == 0) {
              continue;
            }
            new_right_tombs.push_back(t - 1);
          }

          for (int i = 1; i < right_leaf->GetSize(); i++) {
            right_leaf->SetValueAt(i - 1, right_leaf->ValueAt(i));
            right_leaf->SetKeyAt(i - 1, right_leaf->KeyAt(i));
          }
          right_leaf->SetSize(right_leaf->GetSize() - 1);
          right_leaf->ResetTombstoneIndexes(new_right_tombs);

          cur_leaf->InsertAt(cur_leaf->GetSize(), moved_key, moved_val);
          if (moved_tomb) {
            cur_leaf->AppendTombstonesFrom({static_cast<size_t>(cur_leaf->GetSize() - 1)});
          }
          if (right_leaf->GetSize() > 0) {
            parent->SetKeyAt(right_idx, right_leaf->KeyAt(0));
          }
          borrowed = true;
        }
      }

      if (borrowed && cur_leaf->GetSize() >= cur_leaf->GetMinSize()) {
        break;
      }

      // Coalesce. Choose a recipient that has enough capacity.
      bool can_merge_left = false;
      bool can_merge_right = false;
      if (left_idx >= 0) {
        auto left_guard = bpm_->ReadPage(parent->ValueAt(left_idx));
        auto *left_leaf = left_guard.template As<LeafPage>();
        int left_capacity = std::min(left_leaf->GetMaxSize(), static_cast<int>(LEAF_PAGE_SLOT_CNT));
        can_merge_left = left_leaf->GetSize() + cur_leaf->GetSize() <= left_capacity;
      }
      if (right_idx < parent->GetSize()) {
        auto right_guard = bpm_->ReadPage(parent->ValueAt(right_idx));
        auto *right_leaf = right_guard.template As<LeafPage>();
        can_merge_right = cur_leaf->GetSize() + right_leaf->GetSize() <= cur_capacity;
      }

      if (left_idx >= 0 && can_merge_left) {
        auto left_guard = bpm_->WritePage(parent->ValueAt(left_idx));
        auto *left_leaf = left_guard.template AsMut<LeafPage>();

        auto recipient_tomb_keys = left_leaf->GetTombstones();
        auto donor_tomb_keys = cur_leaf->GetTombstones();
        for (int i = 0; i < cur_leaf->GetSize(); i++) {
          left_leaf->InsertAt(left_leaf->GetSize(), cur_leaf->KeyAt(i), cur_leaf->ValueAt(i));
        }

        left_leaf->ResetTombstoneIndexes({});
        for (const auto &tk : recipient_tomb_keys) {
          int p = left_leaf->LowerBound(tk, comparator_);
          if (p < left_leaf->GetSize() && comparator_(left_leaf->KeyAt(p), tk) == 0) {
            left_leaf->AppendTombstonesFrom({static_cast<size_t>(p)});
          }
        }
        for (const auto &tk : donor_tomb_keys) {
          int p = left_leaf->LowerBound(tk, comparator_);
          if (p < left_leaf->GetSize() && comparator_(left_leaf->KeyAt(p), tk) == 0) {
            left_leaf->AppendTombstonesFrom({static_cast<size_t>(p)});
          }
        }
        left_leaf->SetNextPageId(cur_leaf->GetNextPageId());

        page_id_t delete_pid = path[level].GetPageId();
        parent->RemoveAt(node_idx);
        path[level].Drop();
        bpm_->DeletePage(delete_pid);
      } else if (right_idx < parent->GetSize() && can_merge_right) {
        auto right_guard = bpm_->WritePage(parent->ValueAt(right_idx));
        auto *right_leaf = right_guard.template AsMut<LeafPage>();

        auto recipient_tomb_keys = cur_leaf->GetTombstones();
        auto donor_tomb_keys = right_leaf->GetTombstones();
        for (int i = 0; i < right_leaf->GetSize(); i++) {
          cur_leaf->InsertAt(cur_leaf->GetSize(), right_leaf->KeyAt(i), right_leaf->ValueAt(i));
        }

        cur_leaf->ResetTombstoneIndexes({});
        for (const auto &tk : recipient_tomb_keys) {
          int p = cur_leaf->LowerBound(tk, comparator_);
          if (p < cur_leaf->GetSize() && comparator_(cur_leaf->KeyAt(p), tk) == 0) {
            cur_leaf->AppendTombstonesFrom({static_cast<size_t>(p)});
          }
        }
        for (const auto &tk : donor_tomb_keys) {
          int p = cur_leaf->LowerBound(tk, comparator_);
          if (p < cur_leaf->GetSize() && comparator_(cur_leaf->KeyAt(p), tk) == 0) {
            cur_leaf->AppendTombstonesFrom({static_cast<size_t>(p)});
          }
        }
        cur_leaf->SetNextPageId(right_leaf->GetNextPageId());

        page_id_t delete_pid = parent->ValueAt(right_idx);
        parent->RemoveAt(right_idx);
        right_guard.Drop();
        bpm_->DeletePage(delete_pid);
      } else {
        break;
      }
    } else {
      auto *cur_internal = path[level].AsMut<InternalPage>();

      // Try borrow from left internal sibling.
      if (left_idx >= 0) {
        auto left_guard = bpm_->WritePage(parent->ValueAt(left_idx));
        auto *left_internal = left_guard.template AsMut<InternalPage>();
        if (left_internal->GetSize() > left_internal->GetMinSize()) {
          auto borrowed_value = left_internal->ValueAt(left_internal->GetSize() - 1);
          auto borrowed_up_key = left_internal->KeyAt(left_internal->GetSize() - 1);
          auto down_key = parent->KeyAt(node_idx);

          int old_size = cur_internal->GetSize();
          cur_internal->SetSize(old_size + 1);
          for (int i = old_size; i > 0; i--) {
            cur_internal->SetValueAt(i, cur_internal->ValueAt(i - 1));
            if (i > 1) {
              cur_internal->SetKeyAt(i, cur_internal->KeyAt(i - 1));
            }
          }
          cur_internal->SetValueAt(0, borrowed_value);
          cur_internal->SetKeyAt(1, down_key);

          left_internal->SetSize(left_internal->GetSize() - 1);
          parent->SetKeyAt(node_idx, borrowed_up_key);
          break;
        }
      }

      // Try borrow from right internal sibling.
      if (right_idx < parent->GetSize()) {
        auto right_guard = bpm_->WritePage(parent->ValueAt(right_idx));
        auto *right_internal = right_guard.template AsMut<InternalPage>();
        if (right_internal->GetSize() > right_internal->GetMinSize()) {
          auto down_key = parent->KeyAt(right_idx);
          auto borrowed_value = right_internal->ValueAt(0);

          int old_size = cur_internal->GetSize();
          cur_internal->SetSize(old_size + 1);
          cur_internal->SetValueAt(old_size, borrowed_value);
          cur_internal->SetKeyAt(old_size, down_key);

          right_internal->RemoveAt(0);
          if (right_internal->GetSize() > 1) {
            parent->SetKeyAt(right_idx, right_internal->KeyAt(1));
          }
          break;
        }
      }

      // Coalesce internals.
      if (left_idx >= 0) {
        auto left_guard = bpm_->WritePage(parent->ValueAt(left_idx));
        auto *left_internal = left_guard.template AsMut<InternalPage>();

        int left_old = left_internal->GetSize();
        int cur_size = cur_internal->GetSize();
        left_internal->SetSize(left_old + cur_size);
        left_internal->SetKeyAt(left_old, parent->KeyAt(node_idx));
        left_internal->SetValueAt(left_old, cur_internal->ValueAt(0));
        for (int i = 1; i < cur_size; i++) {
          left_internal->SetKeyAt(left_old + i, cur_internal->KeyAt(i));
          left_internal->SetValueAt(left_old + i, cur_internal->ValueAt(i));
        }

        page_id_t delete_pid = path[level].GetPageId();
        parent->RemoveAt(node_idx);
        path[level].Drop();
        bpm_->DeletePage(delete_pid);
      } else {
        auto right_guard = bpm_->WritePage(parent->ValueAt(right_idx));
        auto *right_internal = right_guard.template AsMut<InternalPage>();

        int cur_old = cur_internal->GetSize();
        int right_size = right_internal->GetSize();
        cur_internal->SetSize(cur_old + right_size);
        cur_internal->SetKeyAt(cur_old, parent->KeyAt(right_idx));
        cur_internal->SetValueAt(cur_old, right_internal->ValueAt(0));
        for (int i = 1; i < right_size; i++) {
          cur_internal->SetKeyAt(cur_old + i, right_internal->KeyAt(i));
          cur_internal->SetValueAt(cur_old + i, right_internal->ValueAt(i));
        }

        page_id_t delete_pid = parent->ValueAt(right_idx);
        parent->RemoveAt(right_idx);
        right_guard.Drop();
        bpm_->DeletePage(delete_pid);
      }
    }

    level--;
  }

  for (auto &guard : path) {
    guard.Drop();
  }
  shrink_root_if_needed();

  if (!removed) {
    return;
  }

  if constexpr (NumTombs == 0) {
    if (live_key_count_ == 0) {
      WriteRootPageId(bpm_.get(), header_page_id_, INVALID_PAGE_ID);
      return;
    }
  }


}

/*****************************************************************************
 * INDEX ITERATOR
 *****************************************************************************/
/**
 * @brief Input parameter is void, find the leftmost leaf page first, then construct
 * index iterator
 *
 * You may want to implement this while implementing Task #3.
 *
 * @return : index iterator
 */
FULL_INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::Begin() -> INDEXITERATOR_TYPE {
  std::shared_lock<std::shared_mutex> lock(tree_latch_);
  page_id_t root_id = ReadRootPageId(bpm_.get(), header_page_id_);
  if (root_id == INVALID_PAGE_ID) {
    return End();
  }

  page_id_t cur = root_id;
  while (true) {
    auto guard = bpm_->ReadPage(cur);
    auto page = guard.As<BPlusTreePage>();
    if (page->IsLeafPage()) {
      return INDEXITERATOR_TYPE(bpm_, std::make_optional(std::move(guard)), 0);
    }
    auto internal = guard.As<InternalPage>();
    cur = internal->ValueAt(0);
  }
}

/**
 * @brief Input parameter is low key, find the leaf page that contains the input key
 * first, then construct index iterator
 * @return : index iterator
 */
FULL_INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::Begin(const KeyType &key) -> INDEXITERATOR_TYPE {
  std::shared_lock<std::shared_mutex> lock(tree_latch_);
  page_id_t root_id = ReadRootPageId(bpm_.get(), header_page_id_);
  if (root_id == INVALID_PAGE_ID) {
    return End();
  }

  page_id_t cur = root_id;
  while (true) {
    auto guard = bpm_->ReadPage(cur);
    auto page = guard.As<BPlusTreePage>();
    if (page->IsLeafPage()) {
      auto leaf = guard.As<LeafPage>();
      int idx = leaf->LowerBound(key, comparator_);
      return INDEXITERATOR_TYPE(bpm_, std::make_optional(std::move(guard)), idx);
    }
    auto internal = guard.As<InternalPage>();
    int child_idx = internal->UpperBound(key, comparator_) - 1;
    if (child_idx < 0) {
      child_idx = 0;
    }
    cur = internal->ValueAt(child_idx);
  }
}

/**
 * @brief Input parameter is void, construct an index iterator representing the end
 * of the key/value pair in the leaf node
 * @return : index iterator
 */
FULL_INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::End() -> INDEXITERATOR_TYPE { return INDEXITERATOR_TYPE(); }

/**
 * @return Page id of the root of this tree
 *
 * You may want to implement this while implementing Task #3.
 */
FULL_INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::GetRootPageId() -> page_id_t {
  std::shared_lock<std::shared_mutex> lock(tree_latch_);
  return ReadRootPageId(bpm_.get(), header_page_id_);
}

template class BPlusTree<GenericKey<4>, RID, GenericComparator<4>>;

template class BPlusTree<GenericKey<8>, RID, GenericComparator<8>>;
template class BPlusTree<GenericKey<8>, RID, GenericComparator<8>, 3>;
template class BPlusTree<GenericKey<8>, RID, GenericComparator<8>, 2>;
template class BPlusTree<GenericKey<8>, RID, GenericComparator<8>, 1>;
template class BPlusTree<GenericKey<8>, RID, GenericComparator<8>, -1>;

template class BPlusTree<GenericKey<16>, RID, GenericComparator<16>>;

template class BPlusTree<GenericKey<32>, RID, GenericComparator<32>>;

template class BPlusTree<GenericKey<64>, RID, GenericComparator<64>>;

}  // namespace bustub
