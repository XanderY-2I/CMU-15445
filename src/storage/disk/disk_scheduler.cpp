#include "storage/disk/disk_scheduler.h"
#include <vector>
#include "common/macros.h"
#include "storage/disk/disk_manager.h"

namespace bustub {

DiskScheduler::DiskScheduler(DiskManager *disk_manager) : disk_manager_(disk_manager)//初始化+启动后台
{
  background_thread_.emplace([this] { StartWorkerThread(); });
}

DiskScheduler::~DiskScheduler() //关闭后台
{
  request_queue_.Put(std::nullopt);
  if (background_thread_.has_value()) background_thread_->join();
}


void DiskScheduler::Schedule(std::vector<DiskRequest> &requests)//提交磁盘任务
{
  for(auto&req:requests) request_queue_.Put(std::optional<DiskRequest>(std::move(req)));
}


void DiskScheduler::StartWorkerThread()//后台执行任务
{
  while(true)
  {
    auto opt_req=request_queue_.Get();

    if(!opt_req.has_value()) break;

    auto&req =opt_req.value();

    if(req.is_write_) disk_manager_->WritePage(req.page_id_,req.data_);
    else disk_manager_->ReadPage(req.page_id_,req.data_);

    req.callback_.set_value(true);
  }
}

} 