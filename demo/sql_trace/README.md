# HuaDB SQL 执行回放

在仓库根目录运行（Python 3.9+、CMake、C++17 编译器）：

```bash
cmake -S . -B build/debug -DCMAKE_BUILD_TYPE=Debug
cmake --build build/debug --target shell -j4
python3 demo/sql_trace/replay.py
```

打开生成的 `huadb-replay.html`。脚本在临时目录创建数据库、执行 `demo.sql` 并核验主查询与回滚结果。页面保存了本次运行的输入、输出和源码行号，可离线回放。源码链接指向本分支。直接运行 shell 默认关闭采集，设置 `HUADB_SQL_TRACE` 为目标 CSV 路径即可启用；每次进程启动会新写该文件。

默认打开主查询。选择「程序启动」从 main 开始。点击「请求一行」后按「下一步」观察下层 Next 调用，缩进表示调用深度。执行器初始化的输出给出列数以及每列的名称、类型、宽度；返回事件里的 Record 按这些列的顺序展示。nullptr 表示该次拉取没有更多记录。事件覆盖演示中的模块边界、行转换和事务操作，未逐行跟踪整个数据库。

- 主查询在两张堆表上执行 JOIN ON、WHERE、SELECT AS、双键 ORDER BY、LIMIT 和 OFFSET。Bo 被跳过，两个 87 分按 id 决定次序。搜索「优化结果」可对照谓词下推前后的树。
- 下一次用同一 SQL 强制归并连接，同时关闭优化器，便于观察两个物理执行过程。两次的最终结果均为 Ada / Red / 87 和 Di / Blue / 87。
- 最后一组语句展示 FOR UPDATE、UPDATE、DELETE 与 ROLLBACK。回滚前 Cy 为 65 分且 Fay 已删除，回滚后恢复为 Cy 55 分、Fay 99 分。
