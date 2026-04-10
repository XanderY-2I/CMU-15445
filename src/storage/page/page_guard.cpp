#include "storage/page/page_guard.h"
#include <memory>
#include "buffer/arc_replacer.h"
#include "common/macros.h"

namespace bustub {

/**
 * ReadPageGuard 构造函数
 * 仅 BufferPoolManager 可以调用，用于创建有效的读保护。
 */
ReadPageGuard::ReadPageGuard(page_id_t page_id, std::shared_ptr<FrameHeader> frame,
                             std::shared_ptr<ArcReplacer> replacer, std::shared_ptr<std::mutex> bpm_latch,
                             std::shared_ptr<DiskScheduler> disk_scheduler)
    : page_id_(page_id),
      frame_(std::move(frame)),
      replacer_(std::move(replacer)),
      bpm_latch_(std::move(bpm_latch)),
      disk_scheduler_(std::move(disk_scheduler)),
      is_valid_(true) {
}

/**
 * 移动构造函数
 * 通过移动赋值实现。
 */
ReadPageGuard::ReadPageGuard(ReadPageGuard &&that) noexcept { *this = std::move(that); }

/**
 * 移动赋值运算符
 * 释放当前资源，并接管另一个 guard 的资源。
 */
auto ReadPageGuard::operator=(ReadPageGuard &&that) noexcept -> ReadPageGuard & {
  if (this == &that) {
    return *this;
  }
  Drop();

  page_id_ = that.page_id_;
  is_valid_ = that.is_valid_;

  frame_ = std::move(that.frame_);
  replacer_ = std::move(that.replacer_);
  bpm_latch_ = std::move(that.bpm_latch_);
  disk_scheduler_ = std::move(that.disk_scheduler_);

  that.is_valid_ = false;
  return *this;
}

/** 获取当前保护页面的 page_id */
auto ReadPageGuard::GetPageId() const -> page_id_t {
  BUSTUB_ENSURE(is_valid_, "tried to use an invalid read guard");
  return page_id_;
}

/** 获取页面数据（只读） */
auto ReadPageGuard::GetData() const -> const char * {
  BUSTUB_ENSURE(is_valid_, "tried to use an invalid read guard");
  return frame_->GetData();
}

/** 判断页面是否为脏页 */
auto ReadPageGuard::IsDirty() const -> bool {
  BUSTUB_ENSURE(is_valid_, "tried to use an invalid read guard");
  return frame_->is_dirty_;
}

/** 将页面刷新到磁盘 */
void ReadPageGuard::Flush() {
  if (!is_valid_) {
    return;
  }

  if (frame_->is_dirty_) {
    std::promise<bool> promise;
    std::future<bool> future = promise.get_future();

    DiskRequest dq;
    dq.is_write_ = true;
    dq.data_ = frame_->GetDataMut();
    dq.page_id_ = page_id_;
    dq.callback_ = std::move(promise);

    std::vector<DiskRequest> vdq;
    vdq.push_back(std::move(dq));

    disk_scheduler_->Schedule(vdq);

    future.get();
    frame_->is_dirty_ = false;
  }
}

/**
 * 释放 ReadPageGuard
 * - 释放读锁
 * - 减少 pin_count
 * - 若为 0 则允许被替换
 */
void ReadPageGuard::Drop() {
  if (!is_valid_) {
    return;
  }

  frame_->RUnlock();

  std::scoped_lock<std::mutex> lock(*bpm_latch_);

  if (--frame_->pin_count_ == 0) {
    replacer_->SetEvictable(frame_->frame_id_, true);
  }

  is_valid_ = false;
}

/** 析构函数，自动释放资源 */
ReadPageGuard::~ReadPageGuard() { Drop(); }

/**
 * WritePageGuard 构造函数
 * 创建一个写保护 guard。
 */
WritePageGuard::WritePageGuard(page_id_t page_id, std::shared_ptr<FrameHeader> frame,
                               std::shared_ptr<ArcReplacer> replacer, std::shared_ptr<std::mutex> bpm_latch,
                               std::shared_ptr<DiskScheduler> disk_scheduler)
    : page_id_(page_id),
      frame_(std::move(frame)),
      replacer_(std::move(replacer)),
      bpm_latch_(std::move(bpm_latch)),
      disk_scheduler_(std::move(disk_scheduler)),
      is_valid_(true) {
}

/** 移动构造函数 */
WritePageGuard::WritePageGuard(WritePageGuard &&that) noexcept { *this = std::move(that); }

/**
 * 移动赋值运算符
 * 接管另一个 guard 的资源。
 */
auto WritePageGuard::operator=(WritePageGuard &&that) noexcept -> WritePageGuard & {
  if (this == &that) {
    return *this;
  }

  Drop();

  page_id_ = that.page_id_;
  is_valid_ = that.is_valid_;

  frame_ = std::move(that.frame_);
  replacer_ = std::move(that.replacer_);
  bpm_latch_ = std::move(that.bpm_latch_);
  disk_scheduler_ = std::move(that.disk_scheduler_);

  that.is_valid_ = false;

  return *this;
}

/** 获取页面 id */
auto WritePageGuard::GetPageId() const -> page_id_t {
  BUSTUB_ENSURE(is_valid_, "tried to use an invalid write guard");
  return page_id_;
}

/** 获取页面数据（只读） */
auto WritePageGuard::GetData() const -> const char * {
  BUSTUB_ENSURE(is_valid_, "tried to use an invalid write guard");
  return frame_->GetData();
}

/** 获取页面数据（可写） */
auto WritePageGuard::GetDataMut() -> char * {
  BUSTUB_ENSURE(is_valid_, "tried to use an invalid write guard");
  return frame_->GetDataMut();
}

/** 判断页面是否为脏页 */
auto WritePageGuard::IsDirty() const -> bool {
  BUSTUB_ENSURE(is_valid_, "tried to use an invalid write guard");
  return frame_->is_dirty_;
}

/** 将页面刷新到磁盘 */
void WritePageGuard::Flush() { 
  if (!is_valid_) {
    return;
  }

  if (frame_->is_dirty_) {
    std::promise<bool> promise;
    std::future<bool> future = promise.get_future();

    DiskRequest dq;
    dq.is_write_ = true;
    dq.data_ = frame_->GetDataMut();
    dq.page_id_ = page_id_;
    dq.callback_ = std::move(promise);

    std::vector<DiskRequest> vdq;
    vdq.push_back(std::move(dq));

    disk_scheduler_->Schedule(vdq);

    future.get();
    frame_->is_dirty_ = false;
  }
}

/**
 * 释放 WritePageGuard
 * - 释放写锁
 * - 减少 pin_count
 * - 若为 0 则允许被替换
 */
void WritePageGuard::Drop() { 
  if (!is_valid_) {
    return;
  }

  frame_->WUnlock();

  std::scoped_lock<std::mutex> lock(*bpm_latch_);

  if (--frame_->pin_count_ == 0) {
    replacer_->SetEvictable(frame_->frame_id_, true);
  }

  is_valid_ = false;
}

/** 析构函数 */
WritePageGuard::~WritePageGuard() { Drop(); }

}  // namespace bustub