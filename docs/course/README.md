# 课程设计最终汇报材料

- [实验审计与数据分析](EXPERIMENT_AUDIT.md)
- [内核架构与源码级答辩手册](KERNEL_DEFENSE.md)
- [10 分钟汇报蓝图与现场 SQL](PRESENTATION.md)
- [系统架构图](figures/architecture.svg)
- [三种连接算法耗时](figures/join_latency.svg)
- [查询优化效果](figures/optimizer_effect.svg)
- [缓存策略命中率](figures/cache_hit_rate.svg)

所有图表由已提交结果 CSV 生成，使用每配置三次运行的中位数，未造数据。服务器最后执行 `bash scripts/validate_course_final.sh`；如日志被 gitignore 忽略，用 `git add -f results/validation/regression.log` 单独提交（先确认日志不含不宜共享的信息）。
