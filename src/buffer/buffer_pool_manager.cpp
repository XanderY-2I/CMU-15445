
#include "buffer/buffer_pool_manager.h"
#include "buffer/arc_replacer.h"
#include "common/config.h"
#include "common/macros.h"

namespace bustub {

FrameHeader::FrameHeader(frame_id_t frame_id) : frame_id_(frame_id), data_(BUSTUB_PAGE_SIZE, 0) { Reset(); }

FrameHeader::FrameHeader(frame_id_t frame_id, page_id_t page_id)
    : frame_id_(frame_id), page_id_(page_id), data_(BUSTUB_PAGE_SIZE, 0) {
  Reset();
}

auto FrameHeader::GetData() const -> const char * { return data_.data(); }

auto FrameHeader::GetDataMut() -> char * { return data_.data(); }

void FrameHeader::Reset() {
  std::fill(data_.begin(), data_.end(), 0);
  pin_count_.store(0);
  is_dirty_ = false;
  page_id_ = INVALID_FRAME_ID;
}

BufferPoolManager::BufferPoolManager(size_t num_frames, DiskManager *disk_manager, LogManager *log_manager)
    : num_frames_(num_frames),
      next_page_id_(0),
      bpm_latch_(std::make_shared<std::mutex>()),
      replacer_(std::make_shared<ArcReplacer>(num_frames)),
      disk_scheduler_(std::make_shared<DiskScheduler>(disk_manager)),
      log_manager_(log_manager) {
  // Not strictly necessary...
  std::scoped_lock latch(*bpm_latch_);

  // 初始化单调递增计数器（monotonically increasing counter）为 0。
  next_page_id_.store(0);

  // 预先分配所有内存中的 frames。.
  frames_.reserve(num_frames_);

  // 页表（page table）应该正好有 `num_frames_` 个槽（slots），
  // 对应缓冲池中正好 `num_frames_` 个 frame。
  page_table_.reserve(num_frames_);

  // 初始化所有的 frame header，并将空闲 frame 列表（free list）填充所有可能的 frame ID
  // （因为在初始化时，所有 frame 都是空闲的）。
  for (size_t i = 0; i < num_frames_; i++) {
    frames_.push_back(std::make_shared<FrameHeader>(i));
    free_frames_.push_back(static_cast<int>(i));
  }
}

BufferPoolManager::~BufferPoolManager() = default;

auto BufferPoolManager::Size() const -> size_t { return num_frames_; }

auto BufferPoolManager::NewPage() -> page_id_t {
  std::scoped_lock<std::mutex> lock(*bpm_latch_);
  page_id_t pid;
  frame_id_t fid;
  if (!free_frames_.empty()) {
    fid = free_frames_.front();
    free_frames_.pop_front();
  } else {
    auto dfid = replacer_->Evict();
    if (!dfid.has_value()) {
      return INVALID_PAGE_ID;
    }
    fid = dfid.value();
    page_table_.erase(frames_[fid]->page_id_);
    if (frames_[fid]->is_dirty_) {
      SyncWrite(fid);
    }
    frames_[fid]->Reset();
  }
  pid = next_page_id_++;
  auto frame = frames_[fid];
  frame->pin_count_ = 0;
  frame->page_id_ = pid;
  frame->is_dirty_ = false;
  page_table_[pid] = fid;
  replacer_->RecordAccess(fid, pid);
  replacer_->SetEvictable(fid, true);
  return pid;
}

void BufferPoolManager::SyncWrite(frame_id_t fid) {
  std::promise<bool> promise;
  std::future<bool> future = promise.get_future();
  DiskRequest dq;
  dq.is_write_ = true;
  dq.data_ = frames_[fid]->GetDataMut();
  dq.page_id_ = frames_[fid]->page_id_;
  dq.callback_ = std::move(promise);
  std::vector<DiskRequest> vdq;
  vdq.push_back(std::move(dq));
  disk_scheduler_->Schedule(vdq);
  future.get();
}

void BufferPoolManager::SyncRead(frame_id_t fid) {
  std::promise<bool> promise;
  std::future<bool> future = promise.get_future();
  DiskRequest dq;
  dq.is_write_ = false;
  dq.data_ = frames_[fid]->GetDataMut();
  dq.page_id_ = frames_[fid]->page_id_;
  dq.callback_ = std::move(promise);
  std::vector<DiskRequest> vdq;
  vdq.push_back(std::move(dq));
  disk_scheduler_->Schedule(vdq);
  future.get();
}

auto BufferPoolManager::DeletePage(page_id_t page_id) -> bool { 
  std::scoped_lock<std::mutex> lock(*bpm_latch_);
  auto it = page_table_.find(page_id);
  if (it != page_table_.end()) {
    auto fid = it->second;
    auto frame = frames_[fid];
    if (frame->pin_count_ != 0) {
      return false;
    }
    page_table_.erase(it);
    frame->Reset();
    replacer_->Remove(fid);
    free_frames_.emplace_back(fid);
  }
  disk_scheduler_->DeallocatePage(page_id);
  return true;
}

auto BufferPoolManager::CheckedWritePage(page_id_t page_id, AccessType access_type) -> std::optional<WritePageGuard> {
  std::shared_ptr<FrameHeader> frame;
  {
    std::scoped_lock<std::mutex> lock(*bpm_latch_);
    auto it = page_table_.find(page_id);
    if (it != page_table_.end()) {
      frame = frames_[it->second];
      frame->is_dirty_ = true;
      frame->pin_count_++;
      replacer_->RecordAccess(it->second, page_id, access_type);
      replacer_->SetEvictable(it->second, false);
    } else {
      if (!free_frames_.empty()) {
        auto fid = free_frames_.front();
        free_frames_.pop_front();
        frame = frames_[fid];
        frame->page_id_ = page_id;
        frame->is_dirty_ = true;
        frame->pin_count_ = 1;
        page_table_[page_id] = fid;
        SyncRead(fid);
        replacer_->RecordAccess(fid, page_id, access_type);
        replacer_->SetEvictable(fid, false);
      } else {
        auto dfid = replacer_->Evict();
        if (!dfid.has_value()) {
          return std::nullopt;
        }
        auto fid = dfid.value();
        auto pid = frames_[fid]->page_id_;
        frame = frames_[fid];
        if (frames_[fid]->is_dirty_) {
          SyncWrite(fid);
        }
        frame->Reset();
        page_table_.erase(pid);
        page_table_[page_id] = fid;
        frame->page_id_ = page_id;
        frame->is_dirty_ = true;
        frame->pin_count_ = 1;
        SyncRead(fid);
        replacer_->RecordAccess(fid, page_id, access_type);
        replacer_->SetEvictable(fid, false);
      }
    }
  }
  frame->WLock();
  return WritePageGuard(page_id, frame, replacer_, bpm_latch_, disk_scheduler_);
}

auto BufferPoolManager::CheckedReadPage(page_id_t page_id, AccessType access_type) -> std::optional<ReadPageGuard> {
  std::shared_ptr<FrameHeader> frame;
  {
    std::scoped_lock<std::mutex> lock(*bpm_latch_);
    auto it = page_table_.find(page_id);
    if (it != page_table_.end()) {
      frame = frames_[it->second];
      frame->pin_count_++;
      replacer_->RecordAccess(it->second, page_id, access_type);
      replacer_->SetEvictable(it->second, false);
    } else {
      if (!free_frames_.empty()) {
        auto fid = free_frames_.front();
        free_frames_.pop_front();
        frame = frames_[fid];
        frame->page_id_ = page_id;
        frame->is_dirty_ = false;
        frame->pin_count_ = 1;
        page_table_[page_id] = fid;
        SyncRead(fid);
        replacer_->RecordAccess(fid, page_id, access_type);
        replacer_->SetEvictable(fid, false);
      } else {
        auto dfid = replacer_->Evict();
        if (!dfid.has_value()) {
          return std::nullopt;
        }
        auto fid = dfid.value();
        auto pid = frames_[fid]->page_id_;
        frame = frames_[fid];
        if (frames_[fid]->is_dirty_) {
          SyncWrite(fid);
        }
        frame->Reset();
        page_table_.erase(pid);
        page_table_[page_id] = fid;
        frame->page_id_ = page_id;
        frame->is_dirty_ = false;
        frame->pin_count_ = 1;
        SyncRead(fid);
        replacer_->RecordAccess(fid, page_id, access_type);
        replacer_->SetEvictable(fid, false);
      }
    }
  }
  frame->RLock();
  return ReadPageGuard(page_id, frame, replacer_, bpm_latch_, disk_scheduler_);
}

auto BufferPoolManager::WritePage(page_id_t page_id, AccessType access_type) -> WritePageGuard {
  auto guard_opt = CheckedWritePage(page_id, access_type);

  if (!guard_opt.has_value()) {
    fmt::println(stderr, "\n`CheckedWritePage` failed to bring in page {}\n", page_id);
    std::abort();
  }

  return std::move(guard_opt).value();
}

auto BufferPoolManager::ReadPage(page_id_t page_id, AccessType access_type) -> ReadPageGuard {
  auto guard_opt = CheckedReadPage(page_id, access_type);

  if (!guard_opt.has_value()) {
    fmt::println(stderr, "\n`CheckedReadPage` failed to bring in page {}\n", page_id);
    std::abort();
  }

  return std::move(guard_opt).value();
}

auto BufferPoolManager::FlushPageUnsafe(page_id_t page_id) -> bool {  
  auto it = page_table_.find(page_id);
  if (it != page_table_.end()) {
    auto fid = it->second;
    auto frame = frames_[it->second];
    if (!frame->is_dirty_) {
      return true;
    }
    if (frame->page_id_ == page_id && frame->page_id_ != INVALID_PAGE_ID) {
      SyncWrite(fid);
      frame->is_dirty_ = false;
      return true;
    }
  }
  return false;
}

auto BufferPoolManager::FlushPage(page_id_t page_id) -> bool { 
  std::scoped_lock<std::mutex> lock(*bpm_latch_);
  auto it = page_table_.find(page_id);
  if (it != page_table_.end()) {
    auto fid = it->second;
    auto frame = frames_[it->second];
    if (frame->page_id_ != page_id || page_id == INVALID_PAGE_ID) {
      return false;
    }
    if (frame->is_dirty_) {
      SyncWrite(fid);
      frame->is_dirty_ = false;
      return true;
    }
  }
  return false;
}

void BufferPoolManager::FlushAllPagesUnsafe() {
  for (auto const &[pid, fid] : page_table_) {
    FlushPageUnsafe(pid);
  }
}

void BufferPoolManager::FlushAllPages() {
  std::scoped_lock<std::mutex> lock(*bpm_latch_);
  for (auto const &[pid, fid] : page_table_) {
    FlushPageUnsafe(pid);
  }
}

auto BufferPoolManager::GetPinCount(page_id_t page_id) -> std::optional<size_t> {
  std::scoped_lock<std::mutex> lock(*bpm_latch_);
  auto it = page_table_.find(page_id);
  if (it != page_table_.end()) {
    auto frame = frames_[it->second];
    return frame->pin_count_;
  }
  return {};
}

}  // namespace bustub