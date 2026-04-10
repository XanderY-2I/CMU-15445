
#include "buffer/arc_replacer.h"
#include <optional>
#include "common/config.h"

namespace bustub {
ArcReplacer::ArcReplacer(size_t num_frames) : replacer_size_(num_frames) {}

auto ArcReplacer::Evict() -> std::optional<frame_id_t> 
{
  std::scoped_lock<std::mutex> lock(latch_);
  if (curr_size_ == 0)  return std::nullopt;
  
  auto try_evict_from = [&](std::list<frame_id_t> &list, bool to_mru_ghost) -> std::optional<frame_id_t> 
  {
    for (auto it = list.rbegin(); it != list.rend(); ++it) 
    {
      frame_id_t fid = *it;
      auto ait = alive_map_.find(fid);
      if (ait != alive_map_.end() && ait->second->evictable_) 
      {
        auto status = ait->second;
        list.erase(status->frame_idx_);  // 从存活 list 移除
        if (to_mru_ghost) 
        {
          mru_ghost_.emplace_front(status->page_id_);
          status->arc_status_ = ArcStatus::MRU_GHOST;
          status->ghost_page_idx_ = mru_ghost_.begin();
        } 
        else 
        {
          mfu_ghost_.emplace_front(status->page_id_);
          status->arc_status_ = ArcStatus::MFU_GHOST;
          status->ghost_page_idx_ = mfu_ghost_.begin();
        }
        ghost_map_[status->page_id_] = status;
        alive_map_.erase(fid);
        curr_size_--;
        return fid;
      }
    }
    return std::nullopt;
  };

  // 2. 按照 ARC 优先级策略执行
  std::optional<frame_id_t> victim;
  if (mru_.size() >= mru_target_size_) {
    victim = try_evict_from(mru_, true);  // 优先踢 MRU
    if (!victim) {
      victim = try_evict_from(mfu_, false);  // 找不到再踢 MFU
    }
  } else {
    victim = try_evict_from(mfu_, false);  // 优先踢 MFU
    if (!victim) {
      victim = try_evict_from(mru_, true);  // 找不到再踢 MRU
    }
  }
  return victim;
}

void ArcReplacer::RecordAccess(frame_id_t frame_id, page_id_t page_id, [[maybe_unused]] AccessType access_type) {
  std::scoped_lock<std::mutex> lock(latch_);
  auto ait = alive_map_.find(frame_id);
  if (ait != alive_map_.end()) {
    auto idx = ait->second->frame_idx_;
    if (ait->second->arc_status_ == ArcStatus::MRU) {
      mru_.erase(idx);
    } else if (ait->second->arc_status_ == ArcStatus::MFU) {
      mfu_.erase(idx);
    }
    mfu_.emplace_front(frame_id);
    ait->second->arc_status_ = ArcStatus::MFU;
    ait->second->frame_idx_ = mfu_.begin();
    return;
  }
  auto git = ghost_map_.find(page_id);
  if (git != ghost_map_.end()) 
  {
    auto idx = git->second->ghost_page_idx_;
    if (git->second->arc_status_ == ArcStatus::MRU_GHOST) 
    {
      size_t delta_1 = (mru_ghost_.size() >= mfu_ghost_.size()) ? 1 : (mfu_ghost_.size() / mru_ghost_.size());
      mru_target_size_ = std::min(replacer_size_, mru_target_size_ + delta_1);
      mru_ghost_.erase(idx);
    }
    if (git->second->arc_status_ == ArcStatus::MFU_GHOST) 
    {
      size_t delta_2 = (mfu_ghost_.size() >= mru_ghost_.size()) ? 1 : (mru_ghost_.size() / mfu_ghost_.size());
      mru_target_size_ = (mru_target_size_ > delta_2) ? mru_target_size_ - delta_2 : 0;
      mfu_ghost_.erase(idx);
    }
    mfu_.emplace_front(frame_id);
    git->second->arc_status_ = ArcStatus::MFU;
    git->second->frame_idx_ = mfu_.begin();
    git->second->frame_id_ = frame_id;
    git->second->evictable_ = false;
    alive_map_[frame_id] = git->second;
    ghost_map_.erase(git);
    return;
  }
  if (mru_.size() + mru_ghost_.size() >= replacer_size_) 
  {
    if (!mru_ghost_.empty()) 
    {
      ghost_map_.erase(mru_ghost_.back());
      mru_ghost_.pop_back();
    }
  } 
  else if (mru_.size() + mfu_.size() + mru_ghost_.size() + mfu_ghost_.size() >= 2 * replacer_size_) 
  {
    if (!mfu_ghost_.empty()) 
    {
      ghost_map_.erase(mfu_ghost_.back());
      mfu_ghost_.pop_back();
    }
  }
  mru_.emplace_front(frame_id);
  auto status = std::make_shared<FrameStatus>(page_id, frame_id, false, ArcStatus::MRU);
  status->frame_idx_ = mru_.begin();
  alive_map_[frame_id] = status;
}

/**
 * TODO(P1): 添加实现
 *
 * @brief 切换一个 frame 的状态，使其变为“可驱逐（evictable）”或“不可驱逐（non-evictable）”。
 * 该函数同时负责维护 replacer 的 size。
 * 注意：size 等于当前可驱逐（evictable）条目的数量。
 *
 * 如果某个 frame 之前是 evictable，现在被设置为 non-evictable，
 * 那么 size 应该减一。
 *
 * 如果某个 frame 之前是 non-evictable，现在被设置为 evictable，
 * 那么 size 应该加一。
 *
 * 如果 frame id 是非法的，应抛出异常或终止程序。
 *
 * 在其他情况下（例如状态没有变化），该函数应直接返回，
 * 不修改任何内容。
 *
 * @param frame_id 要修改 evictable 状态的 frame 的 id
 * @param set_evictable 指定该 frame 是否应当被设置为 evictable
 */
void ArcReplacer::SetEvictable(frame_id_t frame_id, bool set_evictable) 
{
  std::scoped_lock<std::mutex> lock(latch_);
  auto it = alive_map_.find(frame_id);
  if (it != alive_map_.end()) 
  {

    if (set_evictable && !it->second->evictable_) curr_size_++;
    else if (!set_evictable && it->second->evictable_) curr_size_--;
    
    it->second->evictable_ = set_evictable;
  }
}

void ArcReplacer::Remove(frame_id_t frame_id) 
{
  std::scoped_lock<std::mutex> lock(latch_);
  auto it = alive_map_.find(frame_id);
  if (it != alive_map_.end()) 
  {
    if (!it->second->evictable_) throw("This frame can't be removed");

    auto idx = it->second->frame_idx_;

    if (it->second->arc_status_ == ArcStatus::MRU) mru_.erase(idx);
    else if (it->second->arc_status_ == ArcStatus::MFU) mfu_.erase(idx);
    
    curr_size_--;
    alive_map_.erase(it);
  }
}

auto ArcReplacer::Size() -> size_t { return curr_size_; }

} 