# 数据库内核课程项目（基于 HuaDB）

本项目是基于清华大学 HuaDB 实验框架开展的数据库内核课程作业，围绕页面存储、缓存管理、日志恢复、事务并发控制、查询执行和查询优化进行学习与实现。它是课程作业版本，不是 HuaDB 官方发行版。

上游项目：[thu-db/huadb](https://github.com/thu-db/huadb)。保留上游 MIT 许可证和版权声明，详见 [LICENSE](LICENSE)。

## 快速开始

需要支持 C++17 的编译器、CMake 3.15+、Make 和 Bash。专项验证脚本需要 Python 3。第三方库源码已随仓库提供，无需另行下载。

| 系统 | 环境准备 |
| --- | --- |
| Linux（Debian/Ubuntu） | `sudo apt update`，然后 `sudo apt install build-essential cmake python3` |
| macOS | 安装 Xcode 命令行工具：`xcode-select --install`；Homebrew 安装：`brew install --formula cmake` |
| Windows | 使用 WSL2 的 Linux 环境，按 Linux 步骤安装依赖；原生 MSVC/PowerShell 不在当前支持范围内 |

在项目根目录的终端执行：

```bash
make debug
make shell
```

也可显式配置构建：

```bash
cmake -S . -B build/debug -DCMAKE_BUILD_TYPE=Debug -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DSIMPLE_CATALOG=OFF
cmake --build build/debug --parallel 2
```

VS Code 请打开整个项目文件夹；仓库自带可共享的 C/C++ 与 CMake 配置，构建后代码提示读取编译数据库。不要使用“运行 C++ 文件”按钮编译整个内核。

进入 shell 后可执行：

```sql
CREATE TABLE students(id int, name varchar(32));
INSERT INTO students VALUES (1, 'Alice');
SELECT * FROM students;
```

SQL 以分号结束，支持多行输入；输入 `\q` 退出。重复演示前先确认同名表是否已存在。不需要解压补丁，构建入口是当前 `src/`。

## 测试与运行

```bash
make debug       # Debug 构建
make lab5        # 累计运行 Lab 0–5 测试
make lab1-only   # 只运行 Lab 1；可替换为 lab2-only 至 lab5-only
make shell       # 启动单机交互终端
```

完整实验应使用普通 Debug 配置。`make lab1-debug` 是上游为 Lab 1 保留的简化目录配置，不是本项目完整功能的默认入口。测试命令需要先成功构建。

数据库文件写入当前工作目录的 `huadb_data/`，请始终在项目根目录启动。`make clean` 删除构建目录；`make destroy` 删除 `huadb_data/` 和 `huadb_test/` 中的数据，执行前请备份。

## 特色功能

### 优化决策解释与执行统计

```sql
SET enable_optimizer_trace = true;
EXPLAIN (optimizer) SELECT * FROM students WHERE id > 0;
SET enable_profile = true;
SELECT * FROM students WHERE id > 0;
SET enable_profile = false;
SET enable_optimizer_trace = false;
```

优化轨迹记录实际优化阶段的计划变化；执行统计记录节点返回行数、初始化与迭代次数，以及执行阶段磁盘访问与耗时。两个开关按连接设置，默认关闭。估算基数与实际行数分别呈现，不将一次耗时作为稳定加速结论。

### LRU / CLOCK 缓存策略与统计

```sql
SET buffer_strategy = clock;
SET reset_buffer_stats = true;
SELECT * FROM students;
SHOW buffer_stats;
SET buffer_strategy = lru;
```

策略和缓存计数为引擎全局状态，默认 LRU。切换到不同策略会沿原有 WAL 路径刷出普通表缓存；重启恢复 LRU。统计包含普通表页的命中、缺页、新建页、淘汰和脏页写回。命中率是页请求命中率，不是查询比例；不保证 CLOCK 在所有负载中优于 LRU。

专项验证在系统终端执行，使用独立临时数据库：

```bash
python3 scripts/verify_observability.py
python3 scripts/compare_buffer_strategies.py
```

对比脚本包含顺序扫描、热点访问及可容纳的循环访问，检查数据和统计。原缓冲池专项用例断言 LRU 的精确顺序，仍以默认 LRU 运行；CLOCK 另有专项验证。

## 仓库结构与上传范围

| 路径 | 用途 |
| --- | --- |
| `src/` | 当前数据库内核源码 |
| `test/` | SQLLogicTest 驱动及 Lab 0–5 用例 |
| `third_party/` | 随项目提供的第三方库及其许可证 |
| `scripts/` | 特色功能验证与缓存对比脚本 |
| `cmake/` | CMake 兼容性配置 |
| `.github/workflows/` | GitHub 自动构建与测试 |
| `.vscode/` | 可共享的编辑器配置，仅保留三个配置文件 |

本地 `docs/`、`archive/`、构建目录、运行数据、备份及日志由 `.gitignore` 排除，不属于 GitHub 交付内容。源码构建和自动测试不依赖这些目录。请保留 LICENSE 和 third_party 中的许可证。

## 当前验证状态

2026-11-16 已应用 Lab 1–5 完整补丁、重新编译，并运行 `make lab5`：28/28 全部通过，退出码为 0。验收环境为本机 Apple Silicon macOS。特色功能专项检查也已通过；其他平台以实际 CI 结果为准。

请遵守课程对实验源码的分享要求。上游明确要求不要公开实验解答，建议使用私有 GitHub 仓库并邀请老师访问。
