# HuaDB 内核源码级答辩手册

基准：`1b77d1d`；下文路径均相对仓库。以 course-final 为准，不混用 lab3/lab4 的独立分支代码。官方框架：[HuaDB 实验文档](https://thu-db.github.io/huadb-doc/)；不是从零开发的生产级数据库。

![系统架构](figures/architecture.svg)

## 1. 总体结构：按一条 SELECT 解释
`src/bin/shell.cpp` main/PlainShell → Connection::SendQuery → `src/database/database_engine.cpp` 解析/Binder → Planner::PlanQuery → Optimizer::Optimize → ExecutorFactory::CreateExecutor → Init/Next → SeqScanExecutor → TableScan → BufferPool::GetPage → Disk::ReadPage。
- Catalog 提供表结构、OID、统计信息；Planner 绑定列与算子；Optimizer 改树而不是访问每一行。
- TransactionManager 管理 xid/cid/快照；LockManager 控制访问冲突；TableScan 判断版本可见性。
- INSERT 的 Table::InsertRecord → TablePage 序列化；日志记录先追加，页面 PageLSN 更新；淘汰脏页必须先刷对应日志。
- Trace 仅记录优化计划和选择依据；ProfileExecutor 包装执行器，统计 Init/Next/输出行数；两者不是新优化算法。

## 2. Lab 1：页面、文件与缓存
源码：`src/common/constants.h:27-33`、`src/table/table_page.h`、`src/table/table_page.cpp:11-55,129-134`、`src/table/table.cpp:20-92`、`src/storage/disk.cpp:72-111`。
- 页 256 B（不是 4 KB），页头 16 B = PageLSN 8 + next_page 4 + lower 2 + upper 2；Slot 4 B = offset 2 + size 2。槽目录从低地址增长，记录从高地址增长。
- 可用记录空间 max(0,upper−lower−4)；最大序列化记录 230 B，包含记录头及 NULL bitmap；空页仍需页头和槽。RID=(page_id,slot_id)。
- 堆表按 page_id 链接，从第一页找有空闲空间的页，没有则新建并连链。物理文件相对路径由 db_oid/table_oid 构成；固定页偏移 page_id×256，按页读写。单条记录超限直接报错，不实现跨页记录；逻辑删除不会自动回收空间。
- 普通缓冲池默认 5 frames，SET buffer_capacity 允许 5–4096；系统表独立缓存。空间满时策略返回 frame 下标，脏页 WAL→Disk::WritePage，再更新映射并复用 frame。淘汰 frame 不会增大单个页的容量。
- LRU 链表+哈希映射，访问平均 O(1)，淘汰 O(1)；CLOCK 引用位+环形指针，Access 设置位，Evict 清位直到找到 0，最坏 O(B)。源码 `src/storage/lru_buffer_strategy.cpp`、`clock_buffer_strategy.h:16-25`、`buffer_pool.cpp:22-39,101-134`。
- 当前没有生产级 pin/unpin 与“所有页不可淘汰”的等待策略，不宣称解决该边界。容量切换走 Flush(true)，默认配置重启恢复。

## 3. Lab 2：恢复
`src/log/log_manager.cpp:173-219,257-416`，`src/log/log_records/`。
- WAL 是持久化顺序约束：脏页写回前对应日志先写出。PageLSN 指示页面最近日志，ATT 记录活动事务最后 LSN，DPT 记录脏页起始 recLSN。
- Analysis 从检查点重建 ATT/DPT；Redo 从 DPT 最小 recLSN 扫描，对符合 DPT 与日志/页状态条件的页重做历史；Undo 根据 ATT 回滚未结束事务，沿 PrevLSN 查找逆操作。
- 本实现逐个 loser 调 Rollback，不是完整 ARIES 全局最大 LSN 优先队列；回滚先刷逆向修改再写 rollback 结束标志，无 CLR，恢复中再次崩溃未完成高级验证。
- 区分教学 crash/restart 命令与操作系统掉电；不宣称实现工业级持久化保证。

## 4. Lab 3：并发与隔离
`src/transaction/transaction_manager.cpp` Begin/GetSnapshot/GetActiveTransactions；`src/executors/seqscan_executor.cpp:9-29`；`src/table/table_scan.cpp:12-74`；`src/transaction/lock_manager.cpp:5-53`。
- final 的版本可见性：自身插入 cid<当前 cid；其他事务不在活跃集且 RC 或 xmin<xid 才可见；删除 xmax 按类似条件判定。注意 final 不是 lab3 分支的 snapshot_max 参数版本。
- RC 在 Scan Init 获取当前活跃集合；RR 使用 BEGIN 保存的活跃集合并结合 xid 边界。重复 Init 可能刷新 RC 集合；不能宣称完整语句级快照或完整 SQL 标准实现。
- 表读 IS，修改扫描 IX；行锁及升级由 LockManager 判断 IS/IX/S/SIX/X 相容性。冲突直接返回 false，由上层报错或回滚处理。
- 没有等待图/周期线程；问“多长时间检测死锁”答：当前不做周期检测，锁申请冲突立即失败；无完整死锁等待机制。

## 5. Lab 4：核心主讲——三种连接
`src/executors/nested_loop_join_executor.cpp`：先物化左输入，每条左记录重置右算子，结果全部物化。若 n/m 为左右行数，k 为结果数，则谓词比较 O(nm)，主要额外存储 O(n+k)。右表为何反复 Init？重置迭代器；不是磁盘缓存淘汰策略。
`src/executors/orderby_executor.cpp` + `merge_join_executor.cpp`：Planner 为两侧插入排序；归并比较键，小的一侧前进；相等则收集重复键区间，输出笛卡尔积。时间 O(n log n+m log m+n+m+k)，当前实现物化输入与输出 O(n+m+k)。
`src/executors/hash_join_executor.cpp:13-60`：固定右侧 Build；哈希表 key→vector<Record>，跳过 NULL，INT/DOUBLE 归一为 double，CHAR/VARCHAR 为字符串；Probe 左侧逐条查找匹配桶，延迟输出全部组合，左列在前右列在后。重复键不覆盖；哈希碰撞由 unordered_map 等值比较解决。期望 O(n+m+k)，坏哈希分布下可能退化，空间 O(m)，不支持溢写。没有自动选小表做 Build；老师问“怎么选择右表”答：本版本由计划的右孩子固定决定，依据不是运行时基数，后续才可增加选小侧策略。
`src/planner/planner.cpp:518+`：SET force_join=none/merge/hash，等值、跨左右输入的列谓词才使用对应计划；反向谓词交换键；不支持的类型/形状回退 NLJ，强制 merge/hash 的外连接显式拒绝。不声称自动代价选择、完整外连接或多键哈希。
`src/executors/executor_factory.h:26+`：同一观测机制无需分别改所有算子。磁盘访问/耗时是查询级；每节点仅统计迭代活动，不是逐算子时间、比较次数。

## 6. Lab 5：优化器
`src/optimizer/optimizer.cpp:452-470,560-713`。
- Normalize/Split：分解 AND、规范谓词；PushDown 将只依赖 A 的条件移至 A 扫描之后、连接之前；保持结果语义。
- Greedy：展平连接树，读取 Catalog 基数及连接列 distinct；选择最小表，平局看连接度；每步仅考虑与当前树相连的候选，估算 |R|×|S|/max(V(R.a),V(S.b))，多边取最大 distinct；选最小估算，重新映射列并保留 residual 谓词。启发式不是测得的时间，不保证全局最优。
- 比较顺序和算法是两个维度：本贪心重排构造 NestedLoopJoin；force_join 实验关闭优化器，不把算法与顺序混在一起。

## 7. 现场演示与追问
1. 先展示 256 B 页布局与 BufferPool::AddToBuffer/FlushPage；说明页满、缓存满、记录过长分别怎么处理。
2. 展示 HashJoin Init/Next 的源码（两屏以内），用 A.key=[1,2,2,NULL]、B.key=[2,2,1,NULL] 解释 5 个输出，不匹配 NULL。
3. 展示 256 行 unique 的 364.913/6.667/5.171 ms 与 65792/512/512 scan rows；说明为何 70.57× 依赖本 NLJ 与缓存容量。
4. 展示谓词下推和贪心重排前后数值，用 EXPLAIN (optimizer) 和 profile 验证。
5. 缓存图强调工作负载依赖，不包装 CLOCK 优于 LRU。
6. 追问代码量：相对 e424d9c（队友整合后的基础）到 1b77d1d，src/ +126/-44，实验脚本 +226，advanced 测试 +159（Git diff 行数，含注释/空行、非纯算法行数）。小组全部代码量需与原始官方 starter 比较，不能使用第三方库总行数。最终提交的新增文档不计入上述统计。
7. 追问平台：CI Ubuntu 24.04；实际服务器完整信息由验证脚本采集，未取得前不要说具体编译器/CPU。真实结果 CSV 是 Debug 执行阶段观测，不是 Release 或生产级性能。
8. 未完成：CLR、等待图死锁检测、Vacuum、外部排序、分组聚合、B+ 树索引不在当前已验收范围。明确区别课程范围和当前官方文档。
