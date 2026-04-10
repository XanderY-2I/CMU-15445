# Lab0 Count-Min Sketch

系统目标：
实现 BusTub Project 0 的 Count-Min Sketch（CMS）数据结构，覆盖插入、估计查询、清空、合并、TopK 与移动语义；在并发插入正确性与性能约束下通过全部公开测试。

## A：Core Data Structure 与 Hashing

基础结构设计的作用：
1. 构建 `depth x width` 的计数矩阵，支持流式频次近似统计。
2. 通过多组种子哈希函数降低冲突导致的高估概率。
3. 约束无效构造参数，避免零宽度/零深度非法状态。
4. 统一模板化实现，兼容 `string/int64_t/int` 等键类型。
5. 为并发插入与后续合并提供稳定存储基础。

```mermaid
flowchart TD
	A[构造 CountMinSketch] --> B{width/depth 是否合法}
	B -- 否 --> C[抛出 invalid_argument]
	B -- 是 --> D[创建 depth 行计数表]
	D --> E[为每行生成带 seed 的哈希函数]
	E --> F[初始化原子计数器为 0]
	F --> G[进入可插入/查询状态]
```

A 主要函数：
1. `CountMinSketch(width, depth)`。
2. `HashFunction(seed)`。
3. 成员：`width_`、`depth_`、`hash_functions_`、`table`。

## B：Insertion 与 Frequency Estimation

插入与查询能力的作用：
1. `Insert(item)` 对每一行命中桶做原子自增，支持并发更新。
2. `Count(item)` 取各行计数最小值，提供频次上界估计。
3. 通过 `memory_order_relaxed` 降低并发同步开销。
4. 在高冲突场景下保持“可高估不低估”的 CMS 性质。
5. 支撑后续 TopK 的候选估计排序。

```mermaid
flowchart TD
	A[Insert(item)] --> B[遍历每一行 i]
	B --> C[hash_i(item) % width]
	C --> D[table[i][col] 原子 +1]
	D --> E{还有下一行?}
	E -- 是 --> B
	E -- 否 --> F[插入完成]

	G[Count(item)] --> H[遍历每一行 i]
	H --> I[读取 table[i][hash_i(item)]]
	I --> J[维护最小值]
	J --> K[返回 min]
```

B 主要函数：
1. `Insert(const KeyType &item)`。
2. `Count(const KeyType &item)`。

## C：Move/Clear/Merge 语义

资源管理与聚合能力的作用：
1. 移动构造与移动赋值支持高效转移内部资源。
2. `Clear()` 可复用同一实例处理新流，避免重复分配。
3. `Merge(other)` 支持分片统计后汇总。
4. 合并前做维度兼容性检查，防止错误聚合。
5. 保持“合并后等价于串接流重建”的语义。

```mermaid
flowchart TD
	A[Move ctor/assign] --> B[转移 table 与 hash 函数]
	B --> C[重置被移动对象宽高]

	D[Clear()] --> E[双层循环写 0]
	E --> F[恢复空状态]

	G[Merge(other)] --> H{width/depth 是否一致}
	H -- 否 --> I[抛出 invalid_argument]
	H -- 是 --> J[逐桶原子累加 other]
	J --> K[合并完成]
```

C 主要函数：
1. `CountMinSketch(CountMinSketch &&other)`。
2. `operator=(CountMinSketch &&other)`。
3. `Clear()`。
4. `Merge(const CountMinSketch &other)`。

## D：TopK 与并发性能

TopK 与性能约束的作用：
1. `TopK(k, candidates)` 将 CMS 估计转为业务可用热门项结果。
2. 候选集估计后排序，返回前 `k` 个频次最高项。
3. 并发测试验证 `Insert` 在线程竞争下正确且可扩展。
4. 性能测试要求相对串行基线加速比大于 `1.2`。
5. 通过原子计数实现无全局锁插入，降低锁竞争。

```mermaid
flowchart TD
	A[TopK(k, candidates)] --> B[遍历候选集合]
	B --> C[调用 Count 得到估计值]
	C --> D[收集 pair<item,count>]
	D --> E[按 count 降序排序]
	E --> F[返回前 k 项]

	G[并发插入测试] --> H[多线程同时 Insert]
	H --> I[校验计数正确]
	I --> J[比较无锁/串行性能]
	J --> K[断言 speedup > 1.2]
```

D 主要函数：
1. `TopK(uint16_t k, const std::vector<KeyType> &candidates)`。
2. `Insert` 的并发路径（原子自增）。

## E：Verification 与 Regression

回归验证的作用：
1. 覆盖基础功能、边界输入、移动语义、并发与性能。
2. 验证 CMS 在碰撞场景（如 `width=1`）下语义正确。
3. 验证 `Clear/Merge/TopK` 在复杂组合场景下稳定。
4. 通过单测结果量化实现完成度。
5. 为后续 Lab1-Lab4 提供可复用 C++ 并发编码基线。

```mermaid
flowchart TD
	A[完成实现] --> B[编译 count_min_sketch_test]
	B --> C[运行全部公开测试]
	C --> D{是否失败}
	D -- 是 --> E[按失败类型修复]
	D -- 否 --> F[检查并发性能断言]
	F --> G{speedup > 1.2}
	G -- 否 --> E
	G -- 是 --> H[记录全绿结论]
```

主要测试集合：
1. `BasicTest1/BasicTest2`：基础插入与频次估计。
2. `EdgeTest1/EdgeTest2`：非法参数与最小维度冲突场景。
3. `MoveTest`：移动构造与移动赋值。
4. `ClearTest` 与 `MergeTest`：重置与合并语义。
5. `ParallelTest/ComplexParallelTest/ContentionRatioTest`：并发正确性与性能。

## 项目总结

Lab0 的核心并不只是“实现一个计数结构”，而是三件事同时成立：
1. 语义正确：Count 取最小值、Merge 可组合、TopK 返回合理排序。
2. 并发正确：多线程插入下计数不丢失、不破坏数据结构。
3. 性能达标：无全局大锁路径可通过 speedup 约束。

总体实现策略复盘：
1. 先保证功能正确（构造、插入、查询、清空、合并、TopK）。
2. 再保证移动语义与边界输入行为。
3. 最后优化并发插入路径，确保性能测试通过。
4. 以全量单测收尾确认稳定性。

---

# Lab0 Debugging 复盘记录

## 1. 背景与目标

本轮目标是完成 Project 0 的 CMS 全功能实现，并满足并发性能测试约束，达到可进入后续课程项目的基线要求。

约束目标：
1. 功能正确：插入、查询、合并、清空、TopK 行为正确。
2. 资源语义正确：移动构造/赋值后对象状态可控。
3. 并发性能达标：多线程插入在正确性与速度上均通过。

## 2. 第一阶段：基础 CMS 能力落地

现象与难点：
1. 需要在模板键类型下统一哈希与计数流程。
2. CMS 结构要求对参数合法性做前置约束。

修复过程：
1. 完成构造函数与哈希函数生成逻辑。
2. 完成 `Insert` 与 `Count` 主路径。
3. 通过基础测试验证频次估计行为。

## 3. 第二阶段：移动语义与状态管理

现象与难点：
1. 需要禁用拷贝语义并支持移动，避免资源重复管理。
2. 被移动对象要有可定义状态，防止后续误用风险。

修复过程：
1. 实现移动构造与移动赋值。
2. 迁移内部表与哈希函数后重置原对象宽高。
3. 通过 `MoveTest` 覆盖最小维度与冲突场景。

## 4. 第三阶段：Clear/Merge/TopK 完整能力

现象与难点：
1. `Merge` 必须处理维度不一致异常路径。
2. `TopK` 需要在候选集合上保证稳定降序输出。

修复过程：
1. 完成 `Clear` 的全表重置。
2. 完成 `Merge` 的维度校验与逐桶累加。
3. 完成 `TopK` 的估计计算、排序与截断。
4. 通过 `MergeTest` 与三组 `TopK` 测试。

## 5. 第四阶段：并发正确性与性能

现象与难点：
1. Insert 需要线程安全，但不能退化为单全局锁。
2. 性能测试显式比较“并行插入”与“串行化插入”。

修复过程：
1. 使用原子计数器进行行列命中桶自增。
2. 采用 `memory_order_relaxed` 减少同步开销。
3. 通过 `ParallelTest` 与 `ComplexParallelTest` 正确性检查。
4. 通过 `ContentionRatioTest` 的 speedup 断言。

## 6. 最终回归结果

最终通过情况：
1. `count_min_sketch_test` 全量通过（13/13）。
2. 并发性能测试显示 speedup 约 `3.88954`，满足 `> 1.2` 要求。
3. 无功能失败、无并发计数错误。

## 7. 关键经验

1. CMS 的正确性核心是“多行哈希 + 最小值估计”，不是简单计数表。
2. Project 0 已经要求并发思维，原子化设计比全局锁更稳。
3. 先过功能、再做并发性能优化，是最省时间的策略。
4. `TopK` 是工程接口层能力，候选集设计会直接影响实用效果。

## 8. 提交前自检清单

1. `CountMinSketch` 所有要求函数已实现且可编译。
2. 并发仅要求 `Insert` 线程安全，其他接口语义正确。
3. `count_min_sketch_test` 全部通过。
4. 性能断言 `speedup > 1.2` 通过。
