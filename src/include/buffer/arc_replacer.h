#pragma once

#include <list>
#include <memory>
#include <mutex>  // NOLINT
#include <optional>
#include <unordered_map>

#include "common/config.h"
#include "common/macros.h"

namespace bustub {

enum class AccessType { Unknown = 0, Lookup, Scan, Index };

// 节点所在位置
enum class ArcStatus { MRU, MFU, MRU_GHOST, MFU_GHOST };

// 描述帧的状态
struct FrameStatus {
  page_id_t page_id_;                              // 页id
  frame_id_t frame_id_;                            // 帧id
  bool evictable_;                                 // 是否可以被换出
  std::list<frame_id_t>::iterator frame_idx_;      // 在活跃链表中的位置
  std::list<page_id_t>::iterator ghost_page_idx_;  // 在幽灵链表中的位置
  ArcStatus arc_status_;                           // 当前属于 ARC 的哪一个列表

  FrameStatus(page_id_t pid, frame_id_t fid, bool ev, ArcStatus st)
      : page_id_(pid), frame_id_(fid), evictable_(ev), arc_status_(st) {}
};

//ArcReplacer 实现 ARC（Adaptive Replacement Cache）替换策略
class ArcReplacer {
 public:
  explicit ArcReplacer(size_t num_frames);

  DISALLOW_COPY_AND_MOVE(ArcReplacer);

  //析构函数
  ~ArcReplacer() = default;

   //选择一个可以被淘汰的帧并返回其 frame_id
  auto Evict() -> std::optional<frame_id_t>;
  
  //记录一次访问（更新 ARC 结构）
  void RecordAccess(frame_id_t frame_id, page_id_t page_id,AccessType access_type = AccessType::Unknown);

  //设置某个帧是否可以被淘汰
  void SetEvictable(frame_id_t frame_id, bool set_evictable);

  // 从 replacer 中移除一个帧（仅当其可淘汰时）
  void Remove(frame_id_t frame_id);

  // 返回当前可被淘汰的帧数量
  auto Size() -> size_t;

 private:
  std::list<frame_id_t> mru_;       // T1：最近访问（短期缓存）
  std::list<frame_id_t> mfu_;       // T2：频繁访问（长期缓存）
  std::list<page_id_t> mru_ghost_;  // B1：T1 的幽灵链表（记录被淘汰的历史）
  std::list<page_id_t> mfu_ghost_;  // B2：T2 的幽灵链表

  
   // 记录当前在缓存中的页（T1 + T2）
   // key 是 frame_id，保证同一个 frame 不会重复
  
  std::unordered_map<frame_id_t, std::shared_ptr<FrameStatus>> alive_map_;

   // 记录幽灵链表中的页（B1 + B2）
   // key 是 page_id，因为 ghost 只关心页面而不是 frame
  std::unordered_map<page_id_t, std::shared_ptr<FrameStatus>> ghost_map_;

  /* 当前可淘汰的帧数量 */
  [[maybe_unused]] size_t curr_size_{0};

  /* ARC 中的目标参数 p（控制 T1 大小） */
  [[maybe_unused]] size_t mru_target_size_{0};

  /* 最大容量（缓存大小） */
  [[maybe_unused]] size_t replacer_size_;

  /* 线程安全锁 */
  std::mutex latch_;
};
} 