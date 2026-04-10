#pragma once
#include <memory>
#include "buffer/arc_replacer.h"
#include "buffer/buffer_pool_manager.h"
#include "storage/disk/disk_scheduler.h"
#include "storage/page/page.h"

namespace bustub {

class BufferPoolManager;
class FrameHeader;

/**
 * 提供页面的线程安全只读访问（RAII）。
 * 多个线程可以同时读取同一页面，但不能修改。
 */
class ReadPageGuard {
  /** 只有 BufferPoolManager 可以创建有效的 guard */
  friend class BufferPoolManager;

 public:
  /** 默认构造，仅用于创建未初始化 guard */
  ReadPageGuard() = default;

  ReadPageGuard(const ReadPageGuard &) = delete;
  auto operator=(const ReadPageGuard &) -> ReadPageGuard & = delete;

  ReadPageGuard(ReadPageGuard &&that) noexcept;
  auto operator=(ReadPageGuard &&that) noexcept -> ReadPageGuard &;

  /** 获取页面 id */
  auto GetPageId() const -> page_id_t;

  /** 获取页面数据（只读） */
  auto GetData() const -> const char *;

  template <class T>
  auto As() const -> const T * {
    return reinterpret_cast<const T *>(GetData());
  }

  /** 是否为脏页 */
  auto IsDirty() const -> bool;

  /** 刷新页面到磁盘 */
  void Flush();

  /** 手动释放 guard */
  void Drop();

  ~ReadPageGuard();

 private:
  /** 仅 BufferPoolManager 可调用的构造函数 */
  explicit ReadPageGuard(page_id_t page_id, std::shared_ptr<FrameHeader> frame,
                         std::shared_ptr<ArcReplacer> replacer,
                         std::shared_ptr<std::mutex> bpm_latch,
                         std::shared_ptr<DiskScheduler> disk_scheduler);

  /** 页面 id */
  page_id_t page_id_;

  /** 保存页面所在 frame */
  std::shared_ptr<FrameHeader> frame_;

  /** 指向 buffer pool 的 replacer */
  std::shared_ptr<ArcReplacer> replacer_;

  /** buffer pool 的锁 */
  std::shared_ptr<std::mutex> bpm_latch_;

  /** 磁盘调度器 */
  std::shared_ptr<DiskScheduler> disk_scheduler_;

  /** guard 是否有效 */
  bool is_valid_{false};
};

/**
 * 提供页面的线程安全写访问（RAII）。
 * 同一时间只允许一个线程修改页面。
 */
class WritePageGuard {
  /** 只有 BufferPoolManager 可以创建 */
  friend class BufferPoolManager;

 public:
  /** 默认构造，仅用于未初始化 guard */
  WritePageGuard() = default;

  WritePageGuard(const WritePageGuard &) = delete;
  auto operator=(const WritePageGuard &) -> WritePageGuard & = delete;

  WritePageGuard(WritePageGuard &&that) noexcept;
  auto operator=(WritePageGuard &&that) noexcept -> WritePageGuard &;

  /** 获取页面 id */
  auto GetPageId() const -> page_id_t;

  /** 获取页面数据（只读） */
  auto GetData() const -> const char *;

  template <class T>
  auto As() const -> const T * {
    return reinterpret_cast<const T *>(GetData());
  }

  /** 获取页面数据（可写） */
  auto GetDataMut() -> char *;

  template <class T>
  auto AsMut() -> T * {
    return reinterpret_cast<T *>(GetDataMut());
  }

  /** 是否为脏页 */
  auto IsDirty() const -> bool;

  /** 刷新页面到磁盘 */
  void Flush();

  /** 手动释放 guard */
  void Drop();

  ~WritePageGuard();

 private:
  /** 仅 BufferPoolManager 可调用 */
  explicit WritePageGuard(page_id_t page_id, std::shared_ptr<FrameHeader> frame,
                          std::shared_ptr<ArcReplacer> replacer,
                          std::shared_ptr<std::mutex> bpm_latch,
                          std::shared_ptr<DiskScheduler> disk_scheduler);

  /** 页面 id */
  page_id_t page_id_;

  /** 页面所在 frame */
  std::shared_ptr<FrameHeader> frame_;

  /** buffer pool replacer */
  std::shared_ptr<ArcReplacer> replacer_;

  /** buffer pool 锁 */
  std::shared_ptr<std::mutex> bpm_latch_;

  /** 磁盘调度器 */
  std::shared_ptr<DiskScheduler> disk_scheduler_;

  /** guard 是否有效 */
  bool is_valid_{false};
};

}  // namespace bustub