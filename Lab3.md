# Lab3 Execution Engine

系统目标：
实现 BusTub Project 3 的执行器与优化规则，覆盖扫描、DML、聚合、连接、排序、窗口函数与 TopN；在正确性、规则命中率、批量执行语义和回归稳定性上通过 p3.00 到 p3.20 测试集。

## A：Access Method 与 DML

基础执行链路的作用：
1. 提供 SeqScan 与 IndexScan 两种访问路径，支持谓词过滤与空表场景。
2. 提供 Insert/Update/Delete 三类 DML，并维护二级索引一致性。
3. 保证批量 Next 语义，避免一次一行导致执行器行为偏差。
4. 正确跳过 tombstone 元组，保持可见数据结果正确。
5. 为后续优化器规则提供可替换的物理执行节点基础。

```mermaid
flowchart TD
	A[SQL 进入执行器] --> B{计划节点类型}
	B -- SeqScan --> C[顺序遍历表堆 + 谓词过滤]
	B -- IndexScan --> D[索引点查或有序 RID 扫描]
	B -- Insert --> E[写表 + 写所有相关索引]
	B -- Update --> F[删旧索引项 + 更新表 + 插新索引项]
	B -- Delete --> G[标记删除 + 删索引项]

	C --> H[批量输出 Tuple]
	D --> H
	E --> I[输出影响行数]
	F --> I
	G --> I
```

A 主要函数：
1. SeqScanExecutor::Init/Next。
2. IndexScanExecutor::Init/Next。
3. InsertExecutor::Init/Next。
4. UpdateExecutor::Init/Next。
5. DeleteExecutor::Init/Next。
6. 优化规则 SeqScanAsIndexScan。

## B：Aggregation 与 Nested Joins

聚合与基础连接能力的作用：
1. 支持 count, sum, min, max 的分组与非分组聚合。
2. 正确处理空输入、NULL 值与 count 语义差异。
3. 支持 NestedLoopJoin 的 INNER 和 LEFT 语义。
4. 支持 NestedIndexJoin 的探测与回表路径。
5. 满足执行器初始化约束，避免违反检查器的生命周期要求。

```mermaid
flowchart TD
	A[子执行器产出 Tuple] --> B{算子类型}
	B -- Aggregation --> C[构建哈希分组表]
	C --> D[输出每组聚合值或空输入默认值]

	B -- NestedLoopJoin --> E[左表逐行驱动右表]
	E --> F{条件命中?}
	F -- 是 --> G[输出匹配行]
	F -- 否且LEFT --> H[输出左行+右侧NULL]

	B -- NestedIndexJoin --> I[左行键探测右索引]
	I --> J{命中?}
	J -- 是 --> K[输出连接结果]
	J -- 否且LEFT --> H
```

B 主要函数：
1. AggregationExecutor::Init/Next。
2. AggregationHashTable 的合并逻辑。
3. AggregateKey 等值比较的 NULL 处理。
4. NestedLoopJoinExecutor::Init/Next。
5. NestedIndexJoinExecutor::Init/Next。

## C：Hash Join 与 Join Rule

哈希连接与规则改写的作用：
1. 用 build/probe 模式替代高成本 NLJ，提高多路连接性能。
2. 支持多键等值连接条件抽取。
3. 支持 INNER 与 LEFT 输出语义。
4. 在谓词左右引用翻转时仍能正确生成连接键。
5. 通过优化器自动把可等值连接的 NLJ 改写为 HashJoin。

```mermaid
flowchart TD
	A[原始计划 NLJ] --> B{谓词可拆为 AND 等值键?}
	B -- 否 --> C[保留 NLJ]
	B -- 是 --> D[改写为 HashJoin]

	D --> E[Build: 右表按连接键建哈希桶]
	E --> F[Probe: 左表逐行探测]
	F --> G{命中?}
	G -- 是 --> H[输出匹配结果]
	G -- 否且LEFT --> I[输出左行+右侧NULL]
```

C 主要函数：
1. HashJoinExecutor::Init/Next。
2. 优化规则 NLJAsHashJoin。
3. 连接键提取与左右列归一化逻辑。

## D：Sort Limit Window TopN

排序与分析函数能力的作用：
1. 支持 ORDER BY 的 ASC DESC 与 NULL 顺序语义。
2. 支持 LIMIT 的批量输出与行数截断。
3. 支持窗口函数 partition by, order by, rank, 累积聚合。
4. 支持 TopN 执行器与 Sort+Limit 到 TopN 的规则改写。
5. 为综合查询提供可组合的稳定执行链。

```mermaid
flowchart TD
	A[输入数据流] --> B{算子}
	B -- Sort --> C[生成排序键并排序]
	B -- Limit --> D[输出前 N 行]
	B -- Window --> E[分区 + 分区内排序 + 窗口计算]
	B -- TopN --> F[有界堆保留最优 N 行]

	C --> D
	D --> G[输出]
	E --> G
	F --> G

	H[优化器] --> I{Sort + Limit?}
	I -- 是 --> J[改写为 TopN]
```

D 主要函数：
1. execution_common.cpp 的排序键与比较器。
2. ExternalMergeSortExecutor::Init/Next。
3. LimitExecutor::Init/Next。
4. WindowFunctionExecutor::Init/Next。
5. TopNExecutor::Init/Next。
6. 优化规则 SortLimitAsTopN。

## E：Verification 与 Regression

回归验证的作用：
1. 证明每个任务阶段的行为正确，不只局部样例通过。
2. 防止优化器规则改写引入执行语义回退。
3. 覆盖基础、连接、聚合、排序、窗口、综合查询全链路。
4. 通过稳定命令链支撑调试过程可复现。
5. 为提交前质量把关。

```mermaid
flowchart TD
	A[完成一轮实现] --> B[编译 sqllogictest]
	B --> C[跑对应阶段测试]
	C --> D{是否失败?}
	D -- 是 --> E[定位失败点并修复]
	D -- 否 --> F[进入下一阶段]
	F --> G[最终跑 p3.00-p3.20]
	G --> H{全绿?}
	H -- 否 --> E
	H -- 是 --> I[记录结论并收尾]
```

主要测试集合：
1. p3.00 到 p3.06：基础执行器。
2. p3.07 到 p3.13：聚合与 nested joins。
3. p3.14 到 p3.15：hash join 与多路 hash join。
4. p3.16 到 p3.20：sort/limit/topn/integration/window。

## 项目总结

Lab3 的核心难点不是写某个单独算子，而是三件事同时成立：
1. 执行器语义正确：批量输出、NULL、LEFT JOIN、窗口排序都对齐预期。
2. 规则改写有效：改写后计划命中检查通过，且结果不变。
3. 回归稳定：分阶段与全量测试都能持续通过。

总体修复策略复盘：
1. 先保证 correctness，再做规则与性能相关改写。
2. 每次只修一类失败，并用对应子测试立即验证。
3. 对执行器生命周期断言失败优先处理，避免隐藏状态错误。
4. 收尾必须跑全量 p3.00 到 p3.20，而不是只看目标用例。

---

# Lab3 Debugging 复盘记录

## 1. 背景与目标

本轮目标是顺序完成 Task1 到 Task4，并在每一阶段跑对应回归，最终通过全量 SQLLogicTest。

约束目标：
1. 功能正确：执行结果与预期一致。
2. 规则正确：额外检查例如 ensure:topn 能命中。
3. 回归稳定：全量 p3.00 到 p3.20 无失败。

## 2. 第一阶段：Task1 基础执行器

现象与难点：
1. 初始代码里多个执行器与规则未实现。
2. 访问路径需要同时覆盖表扫与索引扫。

修复过程：
1. 实现 SeqScan, IndexScan, Insert, Update, Delete。
2. 实现 SeqScan 到 IndexScan 的规则改写。
3. 跑 p3.00 到 p3.06 确认基础链路通过。

## 3. 第二阶段：Task2 聚合与连接

现象与难点：
1. NLJ 在执行器检查中报初始化断言，提示右侧执行器应按左行重新初始化。
2. 聚合键比较需考虑 NULL 语义，否则分组错误。

修复过程：
1. NLJ 改为左流驱动、每个左元组重置右侧遍历。
2. 补齐 Aggregation 与 NestedIndexJoin 逻辑。
3. 调整 AggregateKey 等值逻辑，处理 NULL。
4. 跑 p3.07 到 p3.13 通过。

## 4. 第三阶段：Task3 Hash Join 与规则

现象与难点：
1. 需要支持多键等值条件与左右表达式翻转。
2. LEFT JOIN 的未命中输出必须补 NULL。

修复过程：
1. 实现 HashJoin build/probe。
2. 实现 NLJ 到 HashJoin 规则，支持 AND 条件拆解。
3. 跑 p3.14 与 p3.15 通过。

## 5. 第四阶段：Task4 排序窗口与 TopN

现象与难点：
1. p3.17 报 ensure:topn 未命中，说明缺少 TopN 路径。
2. p3.20 曾出现窗口输出顺序错误，NoSort 下结果顺序不符预期。

修复过程：
1. 实现排序比较器、ExternalMergeSort、Limit、Window、TopN。
2. 增加 Sort+Limit 到 TopN 的规则。
3. 修复窗口函数在带 order by 时的输出顺序映射。
4. 跑 p3.16 到 p3.20 通过。

## 6. 本轮补充修复：中间结果页与排序 run 迭代器

现象与难点：
1. IntermediateResultPage 与 MergeSortRun::Iterator 有未实现 TODO。
2. 需要补齐基础能力，避免后续扩展时出现结构空洞。

修复过程：
1. 实现 IntermediateResultPage 的 Init, InsertTuple, GetTuple, 空间计算。
2. 实现 MergeSortRun 的 Begin, End 与迭代器前进解引用比较。
3. 编译并跑排序相关回归，确认无新增回归。

## 7. 最终回归结果

最终通过情况：
1. p3.00 到 p3.20 全量通过。
2. 失败关键字扫描无命中：wrong result, assertion, failed, notimplemented 等。
3. TopN 规则检查与窗口函数用例均稳定通过。

## 8. 关键经验

1. 执行器工程里，先把生命周期与批处理语义对齐，再优化性能。
2. 规则改写不仅要看速度，还要看 explain 检查与语义一致性。
3. 对窗口函数，计算顺序和输出顺序是两个独立问题，必须分别验证。
4. 每阶段结束都跑对应子集，最后再做全量回归，效率最高。

## 9. 提交前自检清单

1. 执行器无未实现 TODO。
2. 规则改写命中检查通过。
3. p3.00 到 p3.20 全量通过。
4. 新增修复未引入排序与窗口回归。
