# acl_master 服务器框架远程管理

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
| `/?cmd=resource_list` | `{"cmd":"resource_list","data":{}}` | 所有资源组和服务的概览 |
| `/?cmd=resource_stat` | `{"cmd":"resource_stat","data":{"group":"mail_read"}}` | 指定组和组内所有服务的详情 |
| `/?cmd=resource_stat` | `{"cmd":"resource_stat","data":{"path":"/opt/acl-master/conf/service/imap.cf"}}` | 按完整配置路径精确匹配一个服务 |

返回对象包含 status、msg、timestamp（Unix 秒）和 data 数组。参数错误返回 400，组或服务不存在返回 404，错误响应中的 data 为空数组。服务路径只与已加载的配置路径匹配，接口不会打开调用者指定的文件。

每行的 kind 为 group 或 service。group 表示组名，未分组时为空字符串。服务行的 conf 为完整配置路径，组行的 services 为已注册服务数量，proc_total 为 master 管理的 worker 数。state 及指标的单位、取值和采样方式见[资源监控说明](resource_limits.md#资源使用统计与监控)。

### 8. 资源告警和历史事件

继续使用 POST 和原有管理地址。请求体 cmd 必须与 URL 一致。

| URL | 请求体 | 含义 |
|---|---|---|
| `/?cmd=resource_alerts` | `{"cmd":"resource_alerts","data":{}}` | 当前仍处于超限状态的指标 |
| `/?cmd=resource_history` | `{"cmd":"resource_history","data":{"group":"mail_read"}}` | 指定组及组内服务在事件发生时的历史记录 |
| `/?cmd=resource_history` | `{"cmd":"resource_history","data":{"path":"/opt/acl-master/conf/service/imap.cf"}}` | 指定服务历史记录 |

两个命令都允许空对象、单个 group 或单个绝对路径 path。参数错误返回 400。无匹配结果时返回 200 和空数组，历史查询也能匹配已删除服务。返回结构沿用 status、msg、timestamp 和 data。外层 timestamp 为查询时间。每行包含以下字段。

| 字段 | 含义 |
|---|---|
| timestamp | Unix 秒，当前告警为首次确认时间，历史为发生时间 |
| kind、group、conf | group 或 service、组名、组或服务配置文件路径 |
| event、metric | high、recovered 或 oom，指标为 cpu、memory 或 tasks |
| usage_percent、threshold_percent | 当前告警为最近有效采样值和触发阈值，历史为状态变化时的值 |
| oom_delta、oom_kill_delta、oom_group_kill_delta、local_oom_delta | 仅 OOM 事件返回，定义见[资源监控说明](resource_limits.md#资源超限告警与-oom-主动通知) |

历史按写入顺序从新到旧返回，按 resource_history_ttl 排除过期事件，再在全实例共享的最近 resource_history_limit 条记录中筛选。默认保留最近 256 条，不按时间过期。查询不清除或确认告警。

### 9. Prometheus 抓取

在 main.cf 配置 `resource_prometheus = 1` 后，可以向现有管理地址发送 `GET /metrics`。无需请求体和 cmd。成功时返回 HTTP 200 和 `text/plain; version=0.0.4; charset=utf-8`。默认关闭，原有 JSON 命令不变。指标、标签和抓取配置见[资源监控说明](resource_limits.md#prometheus-指标)。
