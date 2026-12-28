# acl_master 服务器框架远程管理

**简体中文** | [English](protocol_EN.md)

## 远程管理功能

---

## 通信协议

采用标准 HTTP 协议，数据体内容为 Json 格式  

### 1. 显示当前所有的服务

请求协议：
```
POST /?cmd=list HTTP/1.1
Host: localhost
Content-Length: 24
Connection: keep-alive
Content-Type: text/json

{"cmd":"list","data":{}}
```

响应协议：
```
HTTP/1.1 200 OK
Date: Tue, 19 Sep 2017 06:51:50 GMT
Server: acl
Content-Type: text/json; charset=utf-8
Content-Length: 552
Connection: Keep-Alive

{"status":200,"msg":"ok","data":[{"status":200,"name":"*.*.*.*:53","type":5,"start":0,"owner":"","path":"/opt/soft/acl-master/libexec/udp-echo","conf":"/opt/soft/acl-master/conf/service/udp-echo.cf","proc_max":1,"proc_prefork":1,"proc_total":1,"proc_avail":1,"throttle_delay":6,"listen_fd_count":0,"notify_addr":"","notify_recipients":"","env":[{"LOG":"/opt/soft/acl-master/var/log/udp-echo"},{"MASTER_LOG":"/opt/soft/acl-master/var/log/acl_master"},{"SERVICE_LOG":"/opt/soft/acl-master/var/log/udp-echo"}],"procs":[{"pid":26036,"start":1505803886}]}]}
```

### 2. 显示指定服务的状态**

请求协议
```
POST /?cmd=stat HTTP/1.1
Host: localhost
Content-Length: 80
Connection: keep-alive
Content-Type: text/json

{"cmd":"stat","data":[{"path":"/opt/soft/acl-master/conf/service/udp-echo.cf"}]}
```

响应协议
```
HTTP/1.1 200 OK
Date: Tue, 19 Sep 2017 06:59:34 GMT
Server: acl
Content-Type: text/json; charset=utf-8
Content-Length: 552
Connection: Keep-Alive

{"status":200,"msg":"ok","data":[{"status":200,"name":"*.*.*.*:53","type":5,"start":0,"owner":"","path":"/opt/soft/acl-master/libexec/udp-echo","conf":"/opt/soft/acl-master/conf/service/udp-echo.cf","proc_max":1,"proc_prefork":1,"proc_total":1,"proc_avail":1,"throttle_delay":6,"listen_fd_count":0,"notify_addr":"","notify_recipients":"","env":[{"LOG":"/opt/soft/acl-master/var/log/udp-echo"},{"MASTER_LOG":"/opt/soft/acl-master/var/log/acl_master"},{"SERVICE_LOG":"/opt/soft/acl-master/var/log/udp-echo"}],"procs":[{"pid":26036,"start":1505803886}]}]}
```

### 3. 停止指定的服务进程

请求协议
```
POST /?cmd=stop HTTP/1.1
Host: localhost
Content-Length: 80
Connection: keep-alive
Content-Type: text/json

{"cmd":"stop","data":[{"path":"/opt/soft/acl-master/conf/service/udp-echo.cf"}]}
```

响应协议
```
HTTP/1.1 200 OK
Date: Tue, 19 Sep 2017 07:02:58 GMT
Server: acl
Content-Type: text/json; charset=utf-8
Content-Length: 104
Connection: Keep-Alive

{"status":200,"msg":"ok","data":[{"status":200,"path":"/opt/soft/acl-master/conf/service/udp-echo.cf"}]}
```

### 4. 启动指定的服务进程

请求协议
```
POST /?cmd=start HTTP/1.1
Host: localhost
Content-Length: 81
Connection: keep-alive
Content-Type: text/json

{"cmd":"start","data":[{"path":"/opt/soft/acl-master/conf/service/udp-echo.cf"}]}
```

响应协议
```
HTTP/1.1 200 OK
Date: Tue, 19 Sep 2017 07:07:27 GMT
Server: acl
Content-Type: text/json; charset=utf-8
Content-Length: 116
Connection: Keep-Alive

{"status":200,"msg":"ok","data":[{"status":200,"name":"*.*.*.*:53","path":"/opt/soft/acl-master/libexec/udp-echo"}]}
```

### 5. 使指定服务进程重读配置

请求协议
```
POST /?cmd=reload HTTP/1.1
Host: localhost
Content-Length: 82
Connection: keep-alive
Content-Type: text/json

{"cmd":"reload","data":[{"path":"/opt/soft/acl-master/conf/service/udp-echo.cf"}]}
```

响应协议
```
HTTP/1.1 200 OK
Date: Tue, 19 Sep 2017 07:09:13 GMT
Server: acl
Content-Type: text/json; charset=utf-8
Content-Length: 137
Connection: Keep-Alive

{"status":200,"msg":"ok","data":[{"status":200,"proc_count":1,"proc_signaled":1,"path":"/opt/soft/acl-master/conf/service/udp-echo.cf"}]}
```

### 6. 给指定服务的进程发送指定信号

请求协议
```
POST /?cmd=signal HTTP/1.1
Host: localhost
Content-Length: 96
Connection: keep-alive
Content-Type: text/json

{"cmd":"signal","signum":"SIGUSR1","data":[{"path":"/opt/soft/acl-master/conf/service/mf.cf"}]}}
```

### 7. 资源组和服务监控

以下两个只读命令沿用 POST、JSON 请求体及原来的管理地址。请求体中的 cmd 必须与 URL 参数一致。原有 list、stat 和 master_config 协议不变。

| URL | 请求体 | 返回范围 |
|---|---|---|
| `/?cmd=resource_list` | `{"cmd":"resource_list","data":{}}` | 所有资源组、服务及启用独立监控的 worker 概览 |
| `/?cmd=resource_stat` | `{"cmd":"resource_stat","data":{"group":"mail_read"}}` | 指定组、后代组和子树内所有服务的详情 |
| `/?cmd=resource_stat` | `{"cmd":"resource_stat","data":{"path":"/opt/acl-master/conf/service/imap.cf"}}` | 按完整配置路径匹配服务及其独立 worker |
| `/?cmd=resource_stat` | `{"cmd":"resource_stat","data":{"pid":1234}}` | 精确查询当前受管的独立 worker |

返回对象包含 status、msg、timestamp（Unix 秒）和 data 数组。参数错误返回 400，组、服务或 worker 不存在返回 404，错误响应中的 data 为空数组。服务路径只与已加载的配置路径匹配，接口不会打开调用者指定的文件。

每行的 kind 为 group、service 或 worker。启用 worker 层时，组和服务查询还包含对应的 worker 行，带服务 conf 和数字 pid。未启用时原有返回行不变。group 表示组名，未分组时为空字符串。服务行的 conf 为完整配置路径，组行的 services 和 proc_total 分别为子树内注册服务数及 master 管理的 worker 数，direct_services 为直属服务数。分组行另含 group_path（以 / 分隔的完整组路径）、parent_group（所属组的父组名，顶层为空）、group_depth（顶层为 1）。组筛选仍以全局唯一组名为参数。state 及指标的单位、取值和采样方式见[资源监控说明](resource_limits.md#资源使用统计与监控)。

### 8. 资源告警和历史事件

继续使用 POST 和原有管理地址。请求体 cmd 必须与 URL 一致。

| URL | 请求体 | 含义 |
|---|---|---|
| `/?cmd=resource_alerts` | `{"cmd":"resource_alerts","data":{}}` | 当前仍处于超限状态的指标 |
| `/?cmd=resource_history` | `{"cmd":"resource_history","data":{"group":"mail_read"}}` | 指定组及组内服务在事件发生时的历史记录 |
| `/?cmd=resource_history` | `{"cmd":"resource_history","data":{"path":"/opt/acl-master/conf/service/imap.cf"}}` | 指定服务及其 worker 的历史记录 |
| `/?cmd=resource_history` | `{"cmd":"resource_history","data":{"pid":1234}}` | 按 PID 查询 worker 历史，PID 可能复用 |

两个命令都允许空对象、单个 group、单个绝对路径 path 或单个正整数 pid。参数错误返回 400。无匹配结果时返回 200 和空数组，历史查询也能匹配已删除服务。返回结构沿用 status、msg、timestamp 和 data。外层 timestamp 为查询时间。每行包含以下字段。

| 字段 | 含义 |
|---|---|
| timestamp | Unix 秒，当前告警为首次确认时间，历史为发生时间 |
| kind、group、conf | group、service 或 worker，组名及配置文件路径 |
| pid | 仅 worker 行返回，代表受管 worker 的进程号 |
| event、metric | high、recovered 或 oom，指标为 cpu、memory 或 tasks |
| usage_percent、threshold_percent | 当前告警为最近有效采样值和触发阈值，历史为状态变化时的值 |
| oom_delta、oom_kill_delta、oom_group_kill_delta、local_oom_delta | 仅 OOM 事件返回，定义见[资源监控说明](resource_limits.md#资源超限告警与-oom-主动通知) |

按组查询当前告警和历史事件时，包含该组及其后代。嵌套事件的 group_path 保存发生时的完整路径，组重挂不会改变既有历史归属。旧记录按原字段 group 匹配。

历史按写入顺序从新到旧返回，按 resource_history_ttl 排除过期事件，再在全实例共享的最近 resource_history_limit 条记录中筛选。默认保留最近 256 条，不按时间过期。查询不清除或确认告警。

### 9. Prometheus 抓取

在 main.cf 配置 `resource_prometheus = 1` 后，可以向现有管理地址发送 `GET /metrics`。无需请求体和 cmd。成功时返回 HTTP 200 和 `text/plain; version=0.0.4; charset=utf-8`。默认关闭，原有 JSON 命令不变。指标、标签和抓取配置见[资源监控说明](resource_limits.md#prometheus-指标)。

### 10. 动态调整与恢复资源额度

使用原管理地址发送 POST 请求，URL 与请求体的 cmd 必须一致。每次从 group、path、pid 中恰选一个。group 为全局唯一组名，path 为服务配置绝对路径，pid 为独立 worker 的正整数进程号。所有目标只匹配该层，调整不会递归写子节点。

| URL | JSON 请求体 |
|---|---|
| `/?cmd=resource_set` | `{"cmd":"resource_set","data":{"group":"mail_read","limits":{"cpu_percent":150,"memory_max":"512M"}}}` |
| `/?cmd=resource_set` | `{"cmd":"resource_set","data":{"path":"/opt/acl-master/conf/service/imap.cf","limits":{"tasks_max":96}}}` |
| `/?cmd=resource_set` | `{"cmd":"resource_set","data":{"pid":1234,"limits":{"cpu_percent":50}}}` |
| `/?cmd=resource_reset` | `{"cmd":"resource_reset","data":{"pid":1234}}` |

resource_set 必须提供非空 limits 对象，键为配置表中的额度后缀，值为数字或字符串，开关使用 "yes" 或 "no"。resource_reset 不带 limits，恢复该目标已加载的全部配置限额。默认设置只作用于当前绑定，详见[运行时额度说明](resource_limits.md#不重启进程调整运行时额度)。

响应保留 status、msg、timestamp、data。成功返回 200 和含一行 resource_stat 详情的数组，有覆盖时标注 runtime_override=1。请求错误返回 400，未找到目标返回 404，绑定不可用、控制器不可用或硬限制低于用量返回 409，内核拒绝写入返回 500，msg 指明回滚结果。错误响应 data 为空数组。

### 11. 额度策略及变更审计

沿用 POST 和原有响应结构，新增字段均可省略。写操作的 mode、ttl、reason 位于 data 内，与 limits 并列。ttl 为 1 到 31536000 的整数秒，reason 为最多 256 字节的字符串。原有 resource_set 默认使用 temporary。仅给出 ttl 时使用 timed。permanent 仅用于组和服务。resource_reset 不接受 ttl 和 limits，可指定单层，默认 all。

| URL | JSON 请求体示例 |
|---|---|
| `/?cmd=resource_set` | `{"cmd":"resource_set","data":{"group":"mail_read","mode":"permanent","reason":"capacity-321","limits":{"memory_max":"768M"}}}` |
| `/?cmd=resource_set` | `{"cmd":"resource_set","data":{"path":"/opt/acl-master/conf/service/imap.cf","mode":"timed","ttl":3600,"limits":{"cpu_percent":150}}}` |
| `/?cmd=resource_reset` | `{"cmd":"resource_reset","data":{"group":"mail_read","mode":"timed","reason":"peak-ended"}}` |
| `/?cmd=resource_overrides` | `{"cmd":"resource_overrides","data":{}}` |
| `/?cmd=resource_audit` | `{"cmd":"resource_audit","data":{"pid":1234}}` |

两项查询允许空对象或单个 group、path、pid 精确筛选。没有记录时返回 200 和空数组。resource_overrides 返回 target、permanent、temporary、timed、expires_at、pending_restore。resource_audit 返回 timestamp、target、conf、action、mode、source、reason、request、before、after、expires_at、status、msg。时间为 Unix 秒。策略优先级、重试和存储见[额度持久化说明](resource_limits.md#额度持久化到期恢复与审计)。

### 12. 在线资源组与服务迁移

Linux 版 resource_list 的顶层字段 online_groups 为 1 表示支持下列 POST。
使用本地 Unix 管理套接字，调用进程须为 root 或与 acl_master 同一有效 UID。
URL 为 /?cmd=命令名，命令名须与 JSON 的 cmd 一致。

```json
{"cmd":"resource_group_create","data":{"group":"mail","cpu_percent":200}}
{"cmd":"resource_group_create","data":{"group":"smtp","parent":"mail","memory_max":"256M"}}
{"cmd":"resource_group_update","data":{"group":"smtp","memory_max":"320M","alert_memory_percent":85}}
{"cmd":"resource_migrate_check","data":{"path":"/opt/acl/conf/service/smtp.cf","group":"smtp"}}
{"cmd":"resource_service_move","data":{"path":"/opt/acl/conf/service/smtp.cf","group":"smtp"}}
{"cmd":"resource_service_move","data":{"path":"/opt/acl/conf/service/smtp.cf","group":"-"}}
{"cmd":"resource_group_delete","data":{"group":"smtp"}}
```

组字段使用 resource_ 后的名称。创建和更新也可用 content 传完整组文件来代替各设置项。
可选的 file 必须等于由组目录和组名解析出的已知配置路径，不能指定任意写入位置。
修改、删除和服务迁移支持传入 master_web 读取的 revision，版本变化时返回 409。
迁移只接受实例内完整的服务配置路径。目标 - 表示移出组，请避免以单个连字符命名组。
预检查不迁移进程，不提交配置，也不预留容量。响应包含 status、msg、timestamp 和 data 数组。
成功为 200，权限不足为 403，冲突或资源不足为 409，应用或回退失败须核查 msg 及实际归属。
操作后使用 resource_stat 核实额度，使用 resource_audit 核实结果。

### 13. 整组和批量迁移

resource_list 返回 batch_moves=1 的 Linux 实例支持以下命令。权限、套接字和 POST
格式沿用第 12 节。下面前两行分别为预检查与执行，预检查不预留资源。
批量迁移最多 32 个服务，必须传绝对路径，不能重复，也不能包含已经位于目标组的服务。

```json
{"cmd":"resource_group_move","data":{"group":"read","parent":"storage","check":1}}
{"cmd":"resource_group_move","data":{"group":"read","parent":"storage"}}
{"cmd":"resource_group_move","data":{"group":"read","parent":"-"}}
{"cmd":"resource_service_batch","data":{"group":"read","paths":["/opt/acl/conf/service/a.cf","/opt/acl/conf/service/b.cf"],"check":1}}
{"cmd":"resource_service_batch","data":{"group":"read","paths":["/opt/acl/conf/service/a.cf","/opt/acl/conf/service/b.cf"]}}
{"cmd":"resource_audit","data":{"transaction":"1798427456-1492546-4"}}
```

parent 为 - 表示提升至顶层，批量命令的 group 为 - 表示移出组。
批量列表也可按顺序传 path0、path1 等，配套的 revision0、revision1 等用于并发版本检查。
整组命令可传源组文件的 revision。旧 resource_group_update 仍只更新组配置。
每次请求返回独立的 transaction 字段。执行前的 102 审计与最终状态使用同一编号，
request 记录受影响的服务路径和归属，before 和 after 记录组路径。重启恢复会写入
migration_recovery。迁移记录沿用资源审计最近 256 条的保留策略。
