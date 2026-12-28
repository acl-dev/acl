# acl_master 文档索引

**简体中文** | [English](README_EN.md)

`acl_master` 负责启动和监督服务进程。你可以通过 `master_web` 控制台或 `master_ctl` 命令行管理服务，也可以直接调用管理接口。

## 文档目录

| 文档 | 主要内容 |
| --- | --- |
| [master_web 安装与操作指南](master_web.md) | 安装控制台、首次登录、分配用户权限和接入远程节点。介绍服务管理、配置比较与回滚、发布审批、灰度发布和健康检查。 |
| [master_ctl 命令行使用指南](master_ctl.md) | 通过单次命令或交互模式查询和控制服务。提供在线调额、资源组迁移、告警查询和脚本调用示例。 |
| [子进程资源管理设计与使用指南](resource_management.md) | 以邮件服务为例，说明 Linux cgroup v2 如何同时约束资源组、服务和单个 Worker，并演示如何配置和验证各层额度。 |
| [资源组与服务限额参考](resource_limits.md) | 查阅配置项的单位、范围及对应的内核文件。涵盖额度持久化、OOM 处理、异常退出恢复、告警通知、Prometheus 指标和集成测试。 |
| [acl_master 管理接口协议](protocol.md) | 说明原生管理接口的 HTTP 请求、JSON 字段和返回状态，提供服务控制、资源查询、调额及迁移的请求示例。 |

## 常用任务

- **首次使用**　从[安装与首次登录](master_web.md#安装与首次登录)进入控制台，或用命令行[连接实例并查看服务列表](master_ctl.md#1-第一次连接)。
- **配置资源限制**　先做[环境检查](resource_management.md#环境检查)，再参考[文件配置示例](resource_management.md#文件配置示例)和[配置项表](resource_limits.md#配置项)。
- **在线调整服务**　短期扩容可用[限时调额](master_ctl.md#6-临时限时与永久调额)。要更改服务默认额度，参见[在线修改基础配置](master_ctl.md#7-在线修改基础配置)。
- **排查内存不足（OOM）**　先查看[告警与历史事件](resource_limits.md#查询当前告警与历史)，再核对[组内 OOM 选择规则](resource_limits.md#组内-oom-选择)。
