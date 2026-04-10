# Lab4 Transaction

系统目标：
实现 BusTub Project 4 的事务子系统，覆盖时间戳可见性、版本链维护、写写冲突检测、索引一致性、回滚与垃圾回收、可串行化校验；在正确性与回归稳定性上通过事务相关样例测试集。

## A：Timestamp Visibility 与 Version Chain

基础可见性链路的作用：
1. 基于 `read_ts/commit_ts/temp_ts` 正确判断元组版本可见性。
2. 支持通过 undo log 重建历史版本，保证快照读一致。
3. 在插入/更新/删除时维护 tuple meta 与 undo link 连续性。
4. 对并发更新提供写写冲突检测，避免脏覆盖。
5. 为后续 abort/gc/serializable 提供统一版本基础设施。

```mermaid
flowchart TD
	A[事务读取或写入请求] --> B{读取路径还是写入路径}
	B -- 读取 --> C[获取 base tuple + undo link]
	C --> D[按 read_ts 收集可见 undo logs]
	D --> E[重建可见版本并返回]

	B -- 写入 --> F[检查 write-write 冲突]
	F --> G[生成或合并 undo log]
	G --> H[更新 tuple meta 与 undo link]
	H --> I[记录 write set]
```

A 主要函数：
1. `CollectUndoLogs`。
2. `ReconstructTuple`。
3. `GenerateNewUndoLog`。
4. `GenerateUpdatedUndoLog`。
5. `TransactionManager::Commit` 中时间戳推进逻辑。

## B：DML Rollback 与 Index Consistency

回滚与索引一致性的作用：
1. `Abort` 时撤销本事务对表堆与索引的所有可见影响。
2. 支持插入后回滚、更新后回滚、删除后回滚三类路径。
3. 保证索引键随版本切换同步回退，不出现“表索引不一致”。
4. 在主键更新场景下保持索引 point lookup 可用。
5. 确保 tainted 事务不会以提交状态泄漏中间结果。

```mermaid
flowchart TD
	A[事务执行 DML] --> B[写入表堆 + 维护索引]
	B --> C{提交还是回滚}
	C -- 提交 --> D[推进 commit_ts 并发布版本]
	C -- 回滚 --> E[遍历 write set]
	E --> F[按 undo log 恢复旧 tuple/meta]
	F --> G[删除错误索引项并恢复旧索引项]
	G --> H[事务标记 ABORTED]
```

B 主要函数：
1. `TransactionManager::Abort`。
2. `InsertExecutor::Next`。
3. `UpdateExecutor::Next`。
4. `DeleteExecutor::Next`。
5. 索引键更新路径中的 old/new key 维护逻辑。

## C：Garbage Collection 与 Watermark

GC 与水位线机制的作用：
1. 用 watermark 表示系统最早活跃读时间戳。
2. 回收不再被任何活跃事务需要的历史版本链。
3. 避免事务映射和 undo log 无限增长。
4. 在 stop-the-world GC 场景下保证链路截断安全。
5. 为长时间运行工作负载维持稳定内存占用。

```mermaid
flowchart TD
	A[触发 GarbageCollection] --> B[读取全局 watermark]
	B --> C[遍历表中版本链]
	C --> D{undo log ts <= watermark?}
	D -- 是 --> E[截断更老版本引用]
	D -- 否 --> F[保留链路]
	E --> G[收集仍被引用 txn]
	F --> G
	G --> H[清理无引用且非运行事务]
```

C 主要函数：
1. `Watermark::AddTxn/RemoveTxn/UpdateCommitTs`。
2. `TransactionManager::GarbageCollection`。
3. `TransactionManager::GetWatermark`。
4. `GetUndoLogOptional` 与 `UpdateUndoLink`。

## D：Serializable Verification

可串行化校验的作用：
1. 在提交阶段阻止谓词读写冲突导致的不可串行化结果。
2. 通过记录 scan predicate 捕获范围读依赖。
3. 对“读快照命中集”和“最新提交视图命中集”做稳定性比较。
4. 保证冲突事务中最多一方成功提交。
5. 保证只读事务不被误判为冲突写事务。

```mermaid
flowchart TD
	A[SERIALIZABLE 事务提交] --> B{是否写事务}
	B -- 否 --> C[直接允许提交]
	B -- 是 --> D[遍历记录过的 scan predicates]
	D --> E[比较快照视图与最新视图谓词命中]
	E --> F{命中结果是否变化}
	F -- 是 --> G[校验失败并 Abort]
	F -- 否 --> H[校验通过并 Commit]
```

D 主要函数：
1. `TransactionManager::VerifyTxn`。
2. `SeqScanExecutor::Init` 中 predicate 记录。
3. `IndexScanExecutor::Init` 中 predicate 记录。
4. `Transaction::AppendScanPredicate`。

## E：Verification 与 Regression

回归验证的作用：
1. 证明每个事务阶段行为正确，而非只通过单点样例。
2. 防止局部修复引入跨模块回归（执行器/事务管理/索引）。
3. 覆盖时间戳、索引一致性、回滚、GC、可串行化五类能力。
4. 保持命令链可复现，便于定位失败与复测。
5. 为提交前质量把关。

```mermaid
flowchart TD
	A[完成一轮实现] --> B[编译目标测试]
	B --> C[先跑定向失败用例]
	C --> D{是否通过}
	D -- 否 --> E[定位并修复]
	D -- 是 --> F[跑事务子集回归]
	F --> G[跑更广二进制回归]
	G --> H{全绿?}
	H -- 否 --> E
	H -- 是 --> I[记录结论并收尾]
```

主要测试集合：
1. `txn_timestamp_test`：版本可见性与时间戳语义。
2. `txn_index_test`：事务下索引一致性与主键更新路径。
3. `txn_abort_serializable_test`：回滚与可串行化冲突场景。
4. `txn_executor_test`：事务执行链路与 GC/watermark 相关行为。
5. 补充回归：`b_plus_tree_*_test` 保障索引层并发与结构稳定。

## 项目总结

Lab4 的核心难点不是某个单点 API，而是三件事同时成立：
1. 版本语义正确：快照读、undo 重建、提交发布一致。
2. 事务状态正确：冲突事务 taint/abort，成功事务正确提交。
3. 回归稳定：索引、一致性、串行化、GC 长链路都可持续通过。

总体修复策略复盘：
1. 先保证 correctness，再处理冲突边界与回归稳定。
2. 每次只修一类失败，并立即用对应事务测试验证。
3. 对跨模块问题优先做“最小改动”修复，降低连锁回归风险。
4. 收尾必须做事务二进制全量回归，而不是只看单个 case。

---

# Lab4 Debugging 复盘记录

## 1. 背景与目标

本轮目标是顺序完成事务相关任务，并在每一阶段跑对应回归，最终保证事务样例与更广回归稳定通过。

约束目标：
1. 功能正确：可见性、冲突检测、提交回滚结果符合预期。
2. 状态正确：`RUNNING/TAINTED/COMMITTED/ABORTED` 迁移无异常。
3. 回归稳定：事务子集与扩展二进制回归无失败。

## 2. 第一阶段：可见性与时间戳基础

现象与难点：
1. 需要统一处理 `temp_ts`、`read_ts`、`commit_ts` 的可见性判断。
2. 历史版本重建依赖 undo log 链条，边界条件多。

修复过程：
1. 实现基于时间戳的 undo log 收集与版本重建。
2. 完善写入路径中的 undo log 生成与合并策略。
3. 以 `txn_timestamp_test` 验证时间戳语义。

## 3. 第二阶段：索引一致性与回滚链路

现象与难点：
1. 主键更新场景中，表数据与索引可见性容易出现中间态不一致。
2. `Abort` 需要同时恢复 tuple 与索引，任何遗漏都会产生脏状态。

修复过程：
1. 完善 `Abort` 中对写集合的恢复流程。
2. 修复更新路径中的索引维护时序：键变更时先删旧键、延后插新键。
3. 以 `txn_index_test` 与 abort 样例验证一致性。

## 4. 第三阶段：GC 与水位线

现象与难点：
1. 需要在不破坏活跃读事务语义前提下裁剪历史版本链。
2. 事务映射清理与 undo 链截断需要一起保证引用安全。

修复过程：
1. 实现 stop-the-world GC 对版本链遍历与裁剪。
2. 基于 watermark 保留仍可能被活跃事务读取的版本。
3. 通过 `txn_executor_test` 中 GC/watermark 路径回归。

## 5. 第四阶段：Serializable 校验

现象与难点：
1. 冲突事务可能同时提交，破坏可串行化语义。
2. 仅靠写写冲突不足以捕获谓词读写冲突。

修复过程：
1. 在扫描执行器记录 serializable 事务的 scan predicate。
2. 在提交阶段实现 `VerifyTxn`，对快照视图与最新视图谓词命中做比较。
3. 将校验限制在写事务，避免只读事务被误判。
4. 通过 `txn_abort_serializable_test` 串行化样例验证。

## 6. 本轮补充修复：Update 主键路径索引维护

现象与难点：
1. 批量主键更新（如 `col1 = col1 + 1`）中，点查索引出现缺失行。
2. 原因是更新过程索引插入顺序导致中间态冲突或覆盖异常。

修复过程：
1. 在更新中对键变化先 `DeleteEntry(old_key)`。
2. 记录延迟插入列表，批次结束后统一 `InsertEntry(new_key)`。
3. 对插入失败显式 taint 并抛出 `duplicate key in update`。
4. 重新回归 `txn_index_test` 并通过。

## 7. 最终回归结果

最终通过情况：
1. 事务样例全通过：`txn_abort_serializable_test`、`txn_executor_test`、`txn_index_test`、`txn_timestamp_test`。
2. 更广二进制回归通过：`b_plus_tree_concurrent_test`、`b_plus_tree_delete_test`、`b_plus_tree_insert_test`、`b_plus_tree_tombstone_test`。
3. 汇总结果为 `ALL_OK=1`。

## 8. 关键经验

1. 事务系统调试要先统一时间戳可见性模型，再排查上层执行器现象。
2. 索引一致性问题常见于“更新主键”这类跨行跨键场景，应优先做批次级顺序设计。
3. 可串行化修复不能只看冲突事务失败，还要验证只读事务不被误杀。
4. 必须保留“定向测试 + 子集回归 + 更广回归”三层验证，才能稳。

## 9. 提交前自检清单

1. 事务路径无关键 TODO 或空实现（尤其 `VerifyTxn`/GC/Abort）。
2. 主键更新、删除回滚、重复键冲突路径都经过样例验证。
3. 事务样例与更广回归都能稳定全绿。
4. 新增修复未引入时间戳与可串行化行为回退。
