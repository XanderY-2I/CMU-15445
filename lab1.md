# Lab1 Buffer Pool Manager

系统目标：
实现 BusTub Project 1 的存储管理核心组件，覆盖 ARC 替换策略、磁盘调度器、缓冲池管理器与页保护（Page Guard）；在并发访问、页替换、刷盘一致性与回归稳定性上通过公开测试集。

## A：ARC Replacer

ARC 替换器的作用：
1. 维护 `MRU/MFU` 两个活跃列表和 `MRU_GHOST/MFU_GHOST` 两个幽灵列表。
2. 依据访问历史在“近期性”和“频次性”之间自适应调整。
3. 通过 `mru_target_size` 动态决定优先从哪侧驱逐。
4. 仅驱逐 evictable frame，和 pin 语义联动。
5. 为 BufferPool 提供稳定候选驱逐策略。

```mermaid
flowchart TD
	A[RecordAccess(frame,page)] --> B{命中活跃列表?}
	B -- 是 --> C[提升到 MFU 头部]
	B -- 否 --> D{命中 Ghost 列表?}
	D -- 命中 MRU_GHOST --> E[增大 MRU 目标并放入 MFU]
	D -- 命中 MFU_GHOST --> F[减小 MRU 目标并放入 MFU]
	D -- 否 --> G[按容量规则裁剪 ghost 后放入 MRU]

	H[Evict] --> I{MRU size >= 目标?}
	I -- 是 --> J[优先从 MRU 尾部找可驱逐]
	I -- 否 --> K[优先从 MFU 尾部找可驱逐]
	J --> L[转入对应 Ghost]
	K --> L
```

A 主要函数：
1. `ArcReplacer::RecordAccess`。
2. `ArcReplacer::Evict`。
3. `ArcReplacer::SetEvictable`。
4. `ArcReplacer::Remove`。
5. `ArcReplacer::Size`。

## B：Disk Scheduler

磁盘调度器的作用：
1. 将读写请求与真正的磁盘 IO 解耦。
2. 使用后台线程串行消费请求队列。
3. 通过 `promise/future` 回调通知请求完成。
4. 统一承接 BufferPool 的同步读写封装。
5. 在关闭阶段安全退出后台线程。

```mermaid
flowchart TD
	A[调用 Schedule 提交请求向量] --> B[写入线程安全 Channel]
	B --> C[后台 StartWorkerThread 循环取任务]
	C --> D{is_write?}
	D -- 是 --> E[DiskManager.WritePage]
	D -- 否 --> F[DiskManager.ReadPage]
	E --> G[callback.set_value(true)]
	F --> G
	G --> H[继续消费下一请求]
```

B 主要函数：
1. `DiskScheduler::Schedule`。
2. `DiskScheduler::StartWorkerThread`。
3. `DiskScheduler` 构造与析构中的线程生命周期管理。

## C：Buffer Pool Manager

缓冲池管理器的作用：
1. 管理 `page_id -> frame_id` 映射与空闲帧列表。
2. 在缺页时从 free list 或 replacer 选择 frame 并换入页面。
3. 在驱逐脏页时保证先刷盘再复用 frame。
4. 维护 `pin_count`、`is_dirty`、`evictable` 的一致性。
5. 提供 `New/Delete/Read/Write/Flush/GetPinCount` 全链路接口。

```mermaid
flowchart TD
	A[CheckedReadPage/CheckedWritePage] --> B{页是否在 page_table}
	B -- 在 --> C[pin_count++ + RecordAccess + SetEvictable(false)]
	B -- 不在 --> D{free_frames 是否可用}
	D -- 是 --> E[取空闲 frame + 读盘]
	D -- 否 --> F[replacer Evict 选择 victim]
	F --> G{victim 脏页?}
	G -- 是 --> H[先刷盘]
	G -- 否 --> I[直接复用]
	H --> J[重置 frame + 读入新页]
	I --> J
	C --> K[返回 PageGuard]
	E --> K
	J --> K
```

C 主要函数：
1. `BufferPoolManager::NewPage`。
2. `BufferPoolManager::DeletePage`。
3. `BufferPoolManager::CheckedReadPage`。
4. `BufferPoolManager::CheckedWritePage`。
5. `BufferPoolManager::FlushPage/FlushAllPages`。
6. `BufferPoolManager::GetPinCount`。
7. 内部同步 IO：`SyncRead`、`SyncWrite`。

## D：Page Guard（RAII 与并发访问）

Page Guard 的作用：
1. 通过 RAII 自动管理页面 latch 与 pin 生命周期。
2. `ReadPageGuard` 提供共享读访问，`WritePageGuard` 提供独占写访问。
3. 在 `Drop`/析构时解锁并在 `pin_count` 归零后恢复可驱逐。
4. 支持 move 语义，避免 guard 复制导致双重释放。
5. 支持显式 `Flush` 将脏页经 DiskScheduler 写回。

```mermaid
flowchart TD
	A[BufferPool 返回 Guard] --> B[Guard 持有 frame 与共享组件]
	B --> C{读还是写 Guard}
	C -- 读 --> D[持有读锁]
	C -- 写 --> E[持有写锁]
	D --> F[Drop/析构]
	E --> F
	F --> G[解锁 + pin_count--]
	G --> H{pin_count==0?}
	H -- 是 --> I[SetEvictable(true)]
	H -- 否 --> J[结束]
```

D 主要函数：
1. `ReadPageGuard` 移动构造/赋值。
2. `ReadPageGuard::Flush`。
3. `ReadPageGuard::Drop`。
4. `WritePageGuard` 移动构造/赋值。
5. `WritePageGuard::Flush`。
6. `WritePageGuard::Drop`。

## E：Verification 与 Regression

回归验证的作用：
1. 覆盖替换策略、磁盘调度、BPM 生命周期与并发访问。
2. 验证 pin/evictable/dirty 联动是否正确。
3. 验证读写并发下无死锁、无数据覆盖异常。
4. 验证基础 IO 回调机制正确完成。
5. 为后续 Lab2-Lab4 的存储与事务能力提供稳定底座。

```mermaid
flowchart TD
	A[完成实现] --> B[编译目标测试]
	B --> C[运行 ARC/Disk/BPM 测试]
	C --> D{是否失败}
	D -- 是 --> E[定位到组件并修复]
	D -- 否 --> F[检查并发与死锁场景]
	F --> G{结果稳定?}
	G -- 否 --> E
	G -- 是 --> H[记录结论并收尾]
```

主要测试集合：
1. `arc_replacer_test`：ARC 行为与目标参数调节路径。
2. `disk_scheduler_test`：异步调度与读写回调。
3. `buffer_pool_manager_test`：页创建、驱逐、并发访问、死锁场景。
4. `page_guard_test`（文件中部分用例 disabled）：RAII 释放与 move 语义。

## 项目总结

Lab1 的核心难点不是实现单个接口，而是三件事同时成立：
1. 替换正确：ARC 能按访问模式自适应给出驱逐候选。
2. 一致性正确：BPM 在读写/驱逐/刷盘中保持页与帧状态一致。
3. 并发稳定：PageGuard + pin + latch 协作下无死锁且结果正确。

总体修复策略复盘：
1. 先打通组件主路径（ARC、调度、BPM、Guard）。
2. 再对 pin_count 与 evictable 状态联动做一致性收敛。
3. 最后用并发与死锁测试做稳定性验证。
4. 收尾以公开测试全绿为准，不只看单点样例。

---

# Lab1 Debugging 复盘记录

## 1. 背景与目标

本轮目标是完成 Project 1 三大组件与 PageGuard，并保证在多线程访问下行为正确、无死锁、可回归。

约束目标：
1. 功能正确：替换、调度、缓冲池接口语义正确。
2. 并发正确：pin/latch/evictable 状态一致且线程安全。
3. 回归稳定：公开测试可重复通过。

## 2. 第一阶段：ARC 替换策略实现

现象与难点：
1. ARC 需要同时维护活跃列表与 ghost 列表，状态迁移较多。
2. `curr_size` 与 `evictable` 数量必须精确同步。

修复过程：
1. 实现 `RecordAccess` 四类路径（活跃命中、两类 ghost 命中、冷 miss）。
2. 实现 `Evict` 按目标参数从 MRU/MFU 侧选择 victim。
3. 实现 `SetEvictable/Remove/Size`，保证 size 语义一致。
4. 通过 ARC 测试验证替换顺序与目标调节。

## 3. 第二阶段：Disk Scheduler 实现

现象与难点：
1. 需要把批量请求安全入队并由后台线程消费。
2. 请求完成必须回填 promise，避免调用方阻塞。

修复过程：
1. `Schedule` 将请求逐个移动入队。
2. `StartWorkerThread` 循环处理读写并完成 callback。
3. 析构时发送 `nullopt` 作为停止信号并 join。
4. 通过 `disk_scheduler_test`。

## 4. 第三阶段：Buffer Pool 主链路

现象与难点：
1. 缺页时需要在 free list 与 replacer 之间正确选择。
2. 驱逐脏页必须先写回，避免覆盖未持久化数据。

修复过程：
1. 完成 `NewPage/DeletePage` 的 frame 生命周期管理。
2. 完成 `CheckedReadPage/CheckedWritePage` 的换入与替换分支。
3. 完成 `FlushPage/FlushAllPages/GetPinCount`。
4. 用 `RecordAccess + SetEvictable(false)` 同步替换器状态。

## 5. 第四阶段：PageGuard RAII 与并发收敛

现象与难点：
1. guard drop/析构必须幂等，防止重复释放。
2. move 语义需要转移所有权并使源对象失效。

修复过程：
1. 实现读写 guard 的 move 构造与 move 赋值。
2. `Drop` 中统一执行 unlock + pin_count-- + evictable 恢复。
3. `Flush` 通过 scheduler 发写请求并等待完成。
4. 结合 BPM 并发测试验证无死锁路径。

## 6. 最终回归结果

本次实测结果：
1. `arc_replacer_test`：2/2 通过。
2. `disk_scheduler_test`：1/1 通过。
3. `buffer_pool_manager_test`：7/7 通过。
4. 总计 10/10 通过（耗时约 6.8s 的 BPM 组）。

## 7. 关键经验

1. BufferPool 的正确性核心在“pin_count 与 evictable 一致性”，不是单独的替换策略。
2. 线程安全不仅是加锁，还要控制锁粒度与持锁时机，避免死锁。
3. PageGuard 的 RAII 可以显著降低资源泄漏和状态错配风险。
4. 先让主路径正确，再迭代性能与可选 leaderboard 优化更稳。

## 8. 提交前自检清单

1. ARC 各路径（hit/ghost hit/cold miss/evict）行为可解释且可复现。
2. DiskScheduler 析构可安全退出，callback 都能触发。
3. BPM 在缺页、驱逐、脏页回写、删除页时状态一致。
4. Guard 的 Drop 与析构幂等，move 后源对象无效。
5. `arc_replacer_test`、`disk_scheduler_test`、`buffer_pool_manager_test` 全绿。
