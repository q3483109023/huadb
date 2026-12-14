# 10 分钟课程汇报：证据式蓝图

原则：不读稿。每页只讲一个问题，用源码、计划树、测试结果和图表作为证据。时长 10 分钟是暂定，按老师要求调整。主讲 HashJoin 与查询优化，存储和恢复并发作为完整架构与备答。

| 页 | 时间 | 页面内容 | 现场必须指向的证据 |
|---|---:|---|---|
| 1 | 0:30 | 基于 HuaDB 的数据库内核实现与算法对照 | 官方来源、Lab 0–5 范围、队员贡献 |
| 2 | 1:00 | 一条 SQL 如何走到磁盘 | figures/architecture.svg；Parser→Binder→Planner→Optimizer→Executor→TableScan→BufferPool→Disk，事务/日志横向关联 |
| 3 | 1:00 | 256B 槽式页、缓存替换和 WAL | 16B 页头、4B 槽、230B 限制；FlushPage；LRU/CLOCK |
| 4 | 1:30 | 三种连接算法，重点 HashJoin | hash_join_executor.cpp Init/Next；固定右 Build、左 Probe、重复键和 NULL |
| 5 | 1:30 | 连接性能与原因 | join_latency.svg；256 unique 三个耗时、扫描次数、I/O；限制 |
| 6 | 1:15 | 谓词下推与贪心重排 | 公式、候选表最小估算、计划前后；连接顺序≠算法 |
| 7 | 1:00 | 观测验证与优化效果 | optimizer_effect.svg；7.21×/4.19×；ProfileExecutor |
| 8 | 0:45 | 缓存策略对照 | cache_hit_rate.svg；工作负载依赖，无速度结论 |
| 9 | 0:30 | 结论、正确性和边界 | 28 基础公开测试、189 正式实验、29 smoke；专项验收以最新日志为准 |
| 10 | 1:00 | 现场 SQL 演示或答辩缓冲 | 见下文 |

## 演示命令（独立临时库）
先在终端执行：
```bash
cd ~/db
BIN="$PWD/build/debug/bin/shell"
DEMO_DIR="$(mktemp -d)"
cd "$DEMO_DIR"
"$BIN"
```
在 shell 中逐行：
```sql
CREATE TABLE da(k int, tag int);
CREATE TABLE db(k int, tag int);
INSERT INTO da VALUES (1,10),(2,20),(2,21),(NULL,99);
INSERT INTO db VALUES (2,200),(2,201),(1,100),(NULL,999);
SET enable_optimizer = false;
SET force_join = hash;
EXPLAIN (optimizer) SELECT da.tag, db.tag FROM da JOIN db ON da.k=db.k;
SET enable_profile = true;
SELECT da.tag, db.tag FROM da JOIN db ON da.k=db.k;
SET force_join = none;
SELECT da.tag, db.tag FROM da JOIN db ON da.k=db.k;
SET force_join = merge;
SELECT da.tag, db.tag FROM da JOIN db ON da.k=db.k;
SET enable_profile = false;
SET force_join = none;
SET enable_optimizer = true;
SET enable_optimizer_trace = true;
EXPLAIN (optimizer) SELECT da.tag FROM da JOIN db ON da.k=db.k WHERE da.k=2;
SHOW buffer_capacity;
SET buffer_capacity = 16;
SET buffer_strategy = clock;
SHOW buffer_stats;
```
预期三种连接的结果多重集合一致（5 行），顺序可能不同。小样本演示功能，不作为耗时结论。退出 shell 后保留或自行删除临时目录；不影响原数据库。

## 备用页
- ARIES：ATT/DPT、PageLSN、Redo/Undo、缺 CLR。
- MVCC：RC/RR 的可见性例子、表行锁、冲突立即失败。
- 源码文件和函数索引：KERNEL_DEFENSE.md。
- 实验原始 CSV、统计口径：EXPERIMENT_AUDIT.md。
- 代码行数：git diff --numstat e424d9c 1b77d1d -- src/ scripts/ test/advanced/（相对整合基线的新增阶段，不是全部小组贡献）。
