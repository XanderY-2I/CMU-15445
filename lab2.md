# Lab2 B+Tree Index

**系统目标：**
实现一个支持插入、删除、范围遍历与并发访问的 B+Tree 索引；在页分裂/合并、重平衡、乐观路径优化场景下保持正确性与稳定性能，并通过 BusTub Project 2 的关键测试集。

## A：Basic Index Operations

**基础索引能力的作用：**
1. 提供单键插入与查询，保证唯一键语义。
2. 维护叶子页有序结构，支持高效二分定位。
3. 在插入触发 overflow 时进行 split，并向上更新父节点。
4. 在删除触发 underflow 时执行 borrow/coalesce，维持 B+Tree 不变量。
5. 为空树与根节点变化提供正确的 root 更新逻辑。

```mermaid
flowchart TD
	A[Insert or Remove 请求] --> B{树为空?}
	B -- 是 --> C[创建叶根并写入]
	B -- 否 --> D[从 root 下降到目标叶]

	D --> E{操作类型}
	E -- Insert --> F{叶页是否溢出?}
	F -- 否 --> G[叶内就地插入]
	F -- 是 --> H[叶分裂 + 向上插入分隔键]

	E -- Remove --> I{叶页是否下溢?}
	I -- 否 --> J[叶内就地删除]
	I -- 是 --> K[借位或合并并逐层修复]

	C --> L[返回]
	G --> L
	H --> L
	J --> L
	K --> L
```

**A 主要函数：**
1. `BPlusTree::Insert`：下降、去重、插入、分裂与上推。
2. `BPlusTree::Remove`：删除、借位、合并、缩根。
3. `BPlusTree::GetValue`：点查路径下降与命中判断。
4. `BPlusTreeLeafPage::InsertAt/DeleteAt`：叶内数组维护与边界检查。
5. `ReadRootPageId/WriteRootPageId`：根页 id 读写一致性。

## B：Rebalance Safety Under Concurrency Tests

**重平衡安全性的作用：**
1. 防止借位/合并时目标页越界写入。
2. 在混合读写压力下保持结构不损坏。
3. 避免删除 miss 走超长慢路径导致测试超时。
4. 保证页删改时父节点键与子指针关系一致。
5. 为 `MixTest1/MixTest2` 提供稳定通过基础。

```mermaid
flowchart TD
	A[Remove 到达叶页] --> B{命中 key?}
	B -- 否 --> C[直接返回, 不做叶链兜底扫描]
	B -- 是 --> D[执行删除]

	D --> E{是否下溢?}
	E -- 否 --> F[结束]
	E -- 是 --> G[检查左兄弟借位条件]
	G --> H{可借且当前可接收?}
	H -- 是 --> I[借位并更新父分隔键]
	H -- 否 --> J[检查右兄弟借位条件]
	J --> K{可借且当前可接收?}
	K -- 是 --> L[借位并更新父分隔键]
	K -- 否 --> M[按容量选择安全合并方向]
	M --> N{左右都不安全?}
	N -- 是 --> O[停止当前层重平衡]
	N -- 否 --> P[执行可行合并并回收页]

	C --> Q[返回]
	F --> Q
	I --> Q
	L --> Q
	O --> Q
	P --> Q
```

**B 主要函数：**
1. `BPlusTree::Remove` 中借位判定与容量检查分支。
2. `BPlusTree::Remove` 中 `can_merge_left/can_merge_right` 选择逻辑。
3. `BPlusTree::Remove` 中删除 miss 早返回逻辑。
4. `BPlusTreeLeafPage::GetMinSize/GetMaxSize` 配合安全边界判断。

## C：Optimistic Path (IO Write Amplification)

**乐观路径优化的作用：**
1. 在无需结构调整时，将写 IO 降到单页级别。
2. 通过“读下降 + 目标页写”的模式减少写锁路径长度。
3. 满足 `OptimisticInsertTest/OptimisticDeleteTest` 的写次数约束。
4. 保留悲观路径回退，覆盖 split/merge 等复杂场景。
5. 在正确性不变前提下提升常见操作效率。

```mermaid
flowchart TD
	A[Insert/Remove 请求] --> B[读锁下降到目标叶]
	B --> C{满足乐观安全条件?}

	C -- 是 --> D[释放读页]
	D --> E[仅重开目标叶写页]
	E --> F[执行就地修改并返回]

	C -- 否 --> G[回退到悲观路径]
	G --> H[root->leaf 写锁 + 结构修复]
	H --> I[返回]

	F --> I
```

**C 主要函数：**
1. `BPlusTree::Insert` 的 optimistic fast path。
2. `BPlusTree::Remove` 的 optimistic fast path。
3. `TracedBufferPoolManager::GetWrites`（通过测试间接验证写放大结果）。

## D：Verification & Regression

**回归验证的作用：**
1. 验证修复是否真实消除崩溃与写放大。
2. 防止“修一个坏一片”的回归。
3. 同时覆盖功能、并发、tombstone 与优化四个维度。
4. 以可复现命令链支撑调试结论。
5. 为提交前稳定性把关。

```mermaid
flowchart TD
	A[目标修复完成] --> B[先跑定向失败用例]
	B --> C{定向通过?}
	C -- 否 --> D[继续定位和修复]
	C -- 是 --> E[跑 insert/delete/tombstone]
	E --> F[跑 concurrent 关键组]
	F --> G{全绿?}
	G -- 否 --> D
	G -- 是 --> H[记录结论并提交]
```

**D 主要测试：**
1. `b_plus_tree_insert_test`（含 `OptimisticInsertTest`）。
2. `b_plus_tree_delete_test`（含 `OptimisticDeleteTest`）。
3. `b_plus_tree_tombstone_test`。
4. `b_plus_tree_concurrent_test`：`InsertTest2/DeleteTest2/MixTest1/MixTest2`。

## 项目总结

Lab2 的核心难点不是某一个 API，而是三个目标同时成立：
1. 结构正确：split/merge/borrow 后仍保持 B+Tree 不变量。
2. 并发稳定：混合压力下不越界、不退化为不可接受慢路径。
3. 优化达标：在安全场景做到单页写，满足 optimistic 测试约束。

### 总体修复策略（复盘）

1. 先修 correctness（ASAN 越界）再做 performance（慢路径）再做 optimization（写放大）。
2. 每次只引入一类改动，并立即用对应目标测试验证。
3. 所有优化都必须保留悲观回退，避免覆盖复杂边界场景。
4. 以完整回归链收尾，而不是只看单个用例通过。

---

# Lab 2 Debugging 复盘记录（B+Tree）

## 1. 背景与目标

这次调试的目标不是“能跑几个样例就行”，而是同时满足三类要求：

1. 功能正确：插入、删除、遍历、tombstone 语义正确。
2. 并发稳定：`InsertTest2/DeleteTest2/MixTest1/MixTest2` 不崩溃、不超时。
3. 性能与实现约束：`OptimisticInsertTest/OptimisticDeleteTest` 的 IO 写次数满足预期（单次操作只写 1 页）。

期间我经历了“功能修好但并发挂”“并发过了但优化测试挂”“优化修了又担心回归”这三轮典型循环。下面按时间线写清楚怎么定位、怎么修。

---

## 2. 第一阶段：先解决并发混合测试中的崩溃（ASAN）

### 2.1 现象

`MixTest2` 在删除路径上触发 ASAN：`heap-buffer-overflow`。

堆栈信息显示问题点落在：

- `BPlusTreeLeafPage::InsertAt`
- 调用链来自 `BPlusTree::Remove`

这说明“删除”逻辑在某些重平衡分支中，把数据插入到一个已经没有容量的位置。

### 2.2 初步判断

删除重平衡路径里最危险的是两类操作：

1. 借位（borrow）时接收页是否还有空间。
2. 合并（coalesce）时接收页能否容纳 donor 全部记录。

如果只看“兄弟是否能借”而不看“当前页是否还能接收”，就会写越界。

### 2.3 第一次修复（不充分）

我先加了叶子页容量相关保护：

1. 借位前检查当前页是否未满。
2. 最小大小判断改成基于安全容量上界（避免和物理槽位不一致）。

结果：崩溃位置变化了，但 `MixTest2` 仍可能溢出。

结论：问题不只在 borrow，还在 coalesce 方向选择。

### 2.4 第二次修复（关键修复）

继续用 ASAN 栈和代码映射定位后，确认是“向左合并”时目标页可能已接近容量上限。

最终修复：

1. 在合并前分别计算：
	- `can_merge_left`
	- `can_merge_right`
2. 仅在目标页容量足够时执行对应方向合并。
3. 两个方向都不安全时，停止当前层重平衡（交给上层后续逻辑处理），避免强行写入。

效果：`MixTest2` 的 ASAN 越界消失。

---

## 3. 第二阶段：处理 `MixTest1` 长时间运行/不稳定

### 3.1 现象

`MixTest1` 有时表现为很慢、像“卡住”，且不同命令环境下表现不一致。

排查后发现有两类噪音：

1. 工具超时、终端任务挂起（例如 `exit 148`）并不等于代码死锁。
2. 旧后台输出混入，导致误判当前 run 的状态。

### 3.2 真正性能热点

在 `Remove` 的 miss 路径里（尤其 `NumTombs==0` 分支），之前有“兜底线性扫描叶链”的逻辑。

这个兜底在并发混合场景下极其昂贵，导致 CPU 很高、测试非常慢。

### 3.3 修复

删除该 miss 兜底线性扫描：

1. 如果在目标叶没找到 key，直接返回。
2. 不再遍历整个叶链“二次确认”。

结果：`MixTest1` 恢复到可接受时长并通过。

---

## 4. 第三阶段：修复 Optimistic IO 测试（写放大问题）

这一阶段的核心是：

“功能对了，但写页次数不对”。

### 4.1 `OptimisticInsertTest` 失败原因

失败信息本质是：

- 期望 `new_writes - base_writes == 1`
- 实际明显更大（根因是每次都 root->leaf 全程写锁）

也就是说，即便只是叶内可原地插入，也做了多页写。

### 4.2 插入优化修复

新增“乐观插入快路径”：

1. 先读锁下降到叶。
2. 只有在“不会 split 且可原地插入”的安全条件满足时，
3. 仅重开目标叶写锁并完成插入。
4. 其他情况回退到原先悲观路径（全路径写锁 + 分裂传播）。

结果：`OptimisticInsertTest` 通过。

---

### 4.3 `OptimisticDeleteTest` 失败原因

在插入修好后，全量回归只剩 `OptimisticDeleteTest` 失败：

- 期望 `new_writes - base_writes == 1`
- 实际 `4`

根因和插入同构：删除路径仍默认 root->leaf 写锁，导致写放大。

### 4.4 删除优化修复

新增“乐观删除快路径”：

1. 读锁下降到目标叶。
2. 若 key 存在，且删除后不会下溢（不触发借位/合并），
3. 仅对目标叶加写锁完成删除，直接返回。
4. 其余复杂场景全部回退到悲观重平衡逻辑。

这次是最终补齐点，使 delete 也达到单页写预期。

结果：`OptimisticDeleteTest` 通过。

---

## 5. 关键教训（我这次踩坑后确认的点）

1. 并发/混合测试里，ASAN 堆栈比“猜测逻辑”更可靠，先锁定具体写越界点再改。
2. 删除重平衡必须同时检查“兄弟可借”和“当前可接收”，两边容量都要看。
3. 合并方向不能写死，必须按容量选择，否则高概率再次越界。
4. “功能正确”不等于“通过 Optimistic 测试”，IO 次数是独立验收维度。
5. 超时、挂起、后台输出混杂会制造假故障，先排除工具层噪音再判断代码问题。

---

## 6. 最终回归结果

经过上述修复后，核心测试通过情况如下：

1. `b_plus_tree_insert_test`：通过（含 `OptimisticInsertTest`）
2. `b_plus_tree_delete_test`：通过（含 `OptimisticDeleteTest`）
3. `b_plus_tree_tombstone_test`：通过
4. `b_plus_tree_concurrent_test` 关键组：
	- `InsertTest2` 通过
	- `DeleteTest2` 通过
	- `MixTest1` 通过
	- `MixTest2` 通过

到这里，之前反复 debug 的主线问题（越界、慢路径、写放大）都已经闭环。

---

## 7. 本次实际修改的核心代码位置

主要集中在：

1. `src/storage/index/b_plus_tree.cpp`
	- `Remove` 的借位/合并容量保护
	- 删除 miss 慢路径移除
	- optimistic insert/delete 快路径

2. `src/storage/page/b_plus_tree_leaf_page.cpp`
	- 配合上层逻辑验证 `InsertAt/DeleteAt` 边界行为（本次根因定位的重要参考点）

> 注：最终实现保留“快路径 + 悲观回退”双通道。这样既满足优化测试，又不牺牲复杂结构变化场景下的正确性。

---

## 8. 调试命令与日志摘录（可复现实验轨迹）

这一节记录本次反复排障中最关键的命令序列与观测结果，便于复现和答辩时解释“为什么这样定位、为什么这样修”。

### 8.1 并发混合测试的反复验证轨迹

1. 早期（包含 DISABLED 过滤器的旧尝试）

```bash
cd /home/xandery/cmu15445/build2 && \
ASAN_OPTIONS=detect_leaks=0 ./test/b_plus_tree_concurrent_test \
	--gtest_also_run_disabled_tests \
	--gtest_filter='BPlusTreeConcurrentTest.DISABLED_InsertTest2:BPlusTreeConcurrentTest.DISABLED_DeleteTest2:BPlusTreeConcurrentTest.DISABLED_MixTest1:BPlusTreeConcurrentTest.DISABLED_MixTest2'
```

观测：`Exit Code: 1`。说明“依赖 DISABLED 名称”并不能稳定反映当前实现状态，后续转为正常测试名验证。

2. 关键单测反复跑（MixTest1）

```bash
cd /home/xandery/cmu15445/build2 && \
make b_plus_tree_concurrent_test -j4 && \
ASAN_OPTIONS=detect_leaks=0 ./test/b_plus_tree_concurrent_test \
	--gtest_filter='BPlusTreeConcurrentTest.MixTest1'
```

观测：历史中出现过 `Exit Code: 1`、`Exit Code: 0`、`Exit Code: 148`。其中 `148` 对应任务被挂起/中断，不是稳定代码结论，因此需要结合同批次其他 run 一起判断。

3. 回归四项并发关键组

```bash
cd /home/xandery/cmu15445/build2 && \
ASAN_OPTIONS=detect_leaks=0 ./test/b_plus_tree_concurrent_test \
	--gtest_filter=BPlusTreeConcurrentTest.InsertTest2:BPlusTreeConcurrentTest.DeleteTest2:BPlusTreeConcurrentTest.MixTest1:BPlusTreeConcurrentTest.MixTest2
```

观测：最终一次完整回归为 `Exit Code: 0`，四项全部通过。

### 8.2 Optimistic 写放大问题的验证命令

1. 全量索引相关测试链路

```bash
cd /home/xandery/cmu15445/build2 && \
make -j4 b_plus_tree_insert_test b_plus_tree_delete_test b_plus_tree_tombstone_test b_plus_tree_concurrent_test && \
ASAN_OPTIONS=detect_leaks=0 ./test/b_plus_tree_insert_test && \
ASAN_OPTIONS=detect_leaks=0 ./test/b_plus_tree_delete_test && \
ASAN_OPTIONS=detect_leaks=0 ./test/b_plus_tree_tombstone_test && \
ASAN_OPTIONS=detect_leaks=0 ./test/b_plus_tree_concurrent_test --gtest_filter=BPlusTreeConcurrentTest.InsertTest2:BPlusTreeConcurrentTest.DeleteTest2:BPlusTreeConcurrentTest.MixTest1:BPlusTreeConcurrentTest.MixTest2
```

观测：最终该命令链 `Exit Code: 0`。

2. 删除优化测试的关键断言（历史失败 -> 修复后通过）

- 失败时现象：`OptimisticDeleteTest` 报 `new_writes - base_writes == 4`，期望 `1`。
- 修复后现象：`OptimisticDeleteTest` 通过，写次数满足单页写约束。

### 8.3 为什么这套命令能证明修复有效

1. 单点验证：先用目标测试（如 `OptimisticDeleteTest`）确认具体症状消失。
2. 组级验证：再跑 insert/delete/tombstone/concurrent 关键组合，排除“修一处坏一片”。
3. 结果判定：同时满足“正确性通过 + 并发通过 + 优化写次数通过”，才视为真正闭环。

---

## 9. 提交前自检清单

1. 不再依赖 DISABLED 测试名作为通过依据。
2. `MixTest1/MixTest2` 在正常过滤器下通过。
3. `OptimisticInsertTest/OptimisticDeleteTest` 通过且写次数符合预期。
4. tombstone 相关测试通过。
5. 删除路径中容量检查与合并方向选择逻辑保留（防止 ASAN 回归）。
