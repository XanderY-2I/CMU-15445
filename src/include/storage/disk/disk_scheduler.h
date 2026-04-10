#pragma once

#include <future>
#include <optional>
#include <thread>
#include <vector>

#include "common/channel.h"
#include "storage/disk/disk_manager.h"

namespace bustub {

// 磁盘请求（读/写任务）
struct DiskRequest {
  bool is_write_;          // true=写，false=读
  char *data_;             // 数据缓冲区（读入或写出）
  page_id_t page_id_;      // 页ID
  std::promise<bool> callback_;  // 用于通知请求完成
};

class DiskScheduler {
 public:
  // 构造：传入底层磁盘管理器
  explicit DiskScheduler(DiskManager *disk_manager);

  // 析构：结束后台线程
  ~DiskScheduler();

  // 提交一批磁盘请求（生产者）
  void Schedule(std::vector<DiskRequest> &requests);

  // 后台线程执行函数（消费者）
  void StartWorkerThread();

  using DiskSchedulerPromise = std::promise<bool>;

  // 创建一个 promise（用于测试或扩展）
  auto CreatePromise() -> DiskSchedulerPromise { return {}; }

  // 删除磁盘上的某个页
  void DeallocatePage(page_id_t page_id) { disk_manager_->DeletePage(page_id); }

 private:
  DiskManager *disk_manager_;  // 磁盘管理器（真正执行IO）

  // 线程安全队列（生产者-消费者模型）
  Channel<std::optional<DiskRequest>> request_queue_;

  // 后台工作线程
  std::optional<std::thread> background_thread_;
};

}