# Remote administration of acl_master

[简体中文](protocol.md) | **English**

## Remote management operations

Use this endpoint to list services, query status, control workers and manage resources.

## Protocol

The management endpoint uses HTTP with JSON bodies.

### 1. List all services

Request
```
POST /?cmd=list HTTP/1.1
Host: localhost
Content-Length: 24
Connection: keep-alive
Content-Type: text/json

{"cmd":"list","data":{}}
```

Response
```
HTTP/1.1 200 OK
Date: Tue, 19 Sep 2017 06:51:50 GMT
Server: acl
Content-Type: text/json; charset=utf-8
Content-Length: 552
Connection: Keep-Alive

{"status":200,"msg":"ok","data":[{"status":200,"name":"*.*.*.*:53","type":5,"start":0,"owner":"","path":"/opt/soft/acl-master/libexec/udp-echo","conf":"/opt/soft/acl-master/conf/service/udp-echo.cf","proc_max":1,"proc_prefork":1,"proc_total":1,"proc_avail":1,"throttle_delay":6,"listen_fd_count":0,"notify_addr":"","notify_recipients":"","env":[{"LOG":"/opt/soft/acl-master/var/log/udp-echo"},{"MASTER_LOG":"/opt/soft/acl-master/var/log/acl_master"},{"SERVICE_LOG":"/opt/soft/acl-master/var/log/udp-echo"}],"procs":[{"pid":26036,"start":1505803886}]}]}
```

### 2. Inspect one service

Request
```
POST /?cmd=stat HTTP/1.1
Host: localhost
Content-Length: 80
Connection: keep-alive
Content-Type: text/json

{"cmd":"stat","data":[{"path":"/opt/soft/acl-master/conf/service/udp-echo.cf"}]}
```

Response
```
HTTP/1.1 200 OK
Date: Tue, 19 Sep 2017 06:59:34 GMT
Server: acl
Content-Type: text/json; charset=utf-8
Content-Length: 552
Connection: Keep-Alive

{"status":200,"msg":"ok","data":[{"status":200,"name":"*.*.*.*:53","type":5,"start":0,"owner":"","path":"/opt/soft/acl-master/libexec/udp-echo","conf":"/opt/soft/acl-master/conf/service/udp-echo.cf","proc_max":1,"proc_prefork":1,"proc_total":1,"proc_avail":1,"throttle_delay":6,"listen_fd_count":0,"notify_addr":"","notify_recipients":"","env":[{"LOG":"/opt/soft/acl-master/var/log/udp-echo"},{"MASTER_LOG":"/opt/soft/acl-master/var/log/acl_master"},{"SERVICE_LOG":"/opt/soft/acl-master/var/log/udp-echo"}],"procs":[{"pid":26036,"start":1505803886}]}]}
```

### 3. Stop a service

Request
```
POST /?cmd=stop HTTP/1.1
Host: localhost
Content-Length: 80
Connection: keep-alive
Content-Type: text/json

{"cmd":"stop","data":[{"path":"/opt/soft/acl-master/conf/service/udp-echo.cf"}]}
```

Response
```
HTTP/1.1 200 OK
Date: Tue, 19 Sep 2017 07:02:58 GMT
Server: acl
Content-Type: text/json; charset=utf-8
Content-Length: 104
Connection: Keep-Alive

{"status":200,"msg":"ok","data":[{"status":200,"path":"/opt/soft/acl-master/conf/service/udp-echo.cf"}]}
```

### 4. Start a service

Request
```
POST /?cmd=start HTTP/1.1
Host: localhost
Content-Length: 81
Connection: keep-alive
Content-Type: text/json

{"cmd":"start","data":[{"path":"/opt/soft/acl-master/conf/service/udp-echo.cf"}]}
```

Response
```
HTTP/1.1 200 OK
Date: Tue, 19 Sep 2017 07:07:27 GMT
Server: acl
Content-Type: text/json; charset=utf-8
Content-Length: 116
Connection: Keep-Alive

{"status":200,"msg":"ok","data":[{"status":200,"name":"*.*.*.*:53","path":"/opt/soft/acl-master/libexec/udp-echo"}]}
```

### 5. Ask workers to reload their configuration

Request
```
POST /?cmd=reload HTTP/1.1
Host: localhost
Content-Length: 82
Connection: keep-alive
Content-Type: text/json

{"cmd":"reload","data":[{"path":"/opt/soft/acl-master/conf/service/udp-echo.cf"}]}
```

Response
```
HTTP/1.1 200 OK
Date: Tue, 19 Sep 2017 07:09:13 GMT
Server: acl
Content-Type: text/json; charset=utf-8
Content-Length: 137
Connection: Keep-Alive

{"status":200,"msg":"ok","data":[{"status":200,"proc_count":1,"proc_signaled":1,"path":"/opt/soft/acl-master/conf/service/udp-echo.cf"}]}
```

### 6. Signal the workers of a service

Request
```
POST /?cmd=signal HTTP/1.1
Host: localhost
Content-Length: 96
Connection: keep-alive
Content-Type: text/json

{"cmd":"signal","signum":"SIGUSR1","data":[{"path":"/opt/soft/acl-master/conf/service/mf.cf"}]}}
```

### 7. Monitor groups and services

Both read-only commands use POST with JSON at the existing management address. The body’s `cmd` must match the URL. The list, stat and master_config protocols remain unchanged.

| URL | Request body | Scope |
|---|---|---|
| `/?cmd=resource_list` | `{"cmd":"resource_list","data":{}}` | All groups, services and individually monitored workers |
| `/?cmd=resource_stat` | `{"cmd":"resource_stat","data":{"group":"mail_read"}}` | The group, descendant groups and services in the subtree |
| `/?cmd=resource_stat` | `{"cmd":"resource_stat","data":{"path":"/opt/acl-master/conf/service/imap.cf"}}` | Service matched by full configuration path and its isolated workers |
| `/?cmd=resource_stat` | `{"cmd":"resource_stat","data":{"pid":1234}}` | One currently managed isolated worker |

Responses contain status, msg, timestamp (Unix seconds) and a data array. Invalid arguments return 400. Missing groups, services or workers return 404. Errors have an empty data array. The server matches loaded paths only and never opens a caller-supplied file for this query.

Each row’s kind is group, service or worker. Enabling worker isolation adds worker rows with service conf and numeric pid to group and service results. Otherwise the original rows remain unchanged. The group field is empty for ungrouped services. Service conf is the full configuration path. The group fields `services` and `proc_total` count registered services and managed workers in the subtree. direct_services counts immediate members. Grouped rows include group_path (slash-separated), parent_group (empty at the root) and group_depth (starts at 1). Filter by globally unique group name. See [monitoring](resource_limits_EN.md#usage-statistics-and-monitoring) for state, units and sampling.

### 8. Resource alerts and event history

Use POST at the same address. The JSON cmd must match the URL.

| URL | Request body | Meaning |
|---|---|---|
| `/?cmd=resource_alerts` | `{"cmd":"resource_alerts","data":{}}` | Metrics still above threshold |
| `/?cmd=resource_history` | `{"cmd":"resource_history","data":{"group":"mail_read"}}` | History for the group and its members at event time |
| `/?cmd=resource_history` | `{"cmd":"resource_history","data":{"path":"/opt/acl-master/conf/service/imap.cf"}}` | History for the service and its workers |
| `/?cmd=resource_history` | `{"cmd":"resource_history","data":{"pid":1234}}` | Worker history by PID. PIDs may be reused. |

Both commands accept an empty object or one group, absolute path or positive integer pid. Invalid arguments return 400. No matches return 200 with an empty array. History includes deleted services. Responses contain status, msg, timestamp and data. The outer timestamp records query time. Each row has the following fields.

| Field | Meaning |
|---|---|
| timestamp | Unix seconds of first confirmation for active alerts or occurrence for historical events |
| kind, group, conf | group, service or worker, group name and configuration path |
| pid | Managed PID, worker rows only |
| event, metric | high, recovered or oom for cpu, memory or tasks |
| usage_percent, threshold_percent | Latest valid sample and threshold for active alerts, values at transition for history |
| oom_delta, oom_kill_delta, oom_group_kill_delta, local_oom_delta | OOM events only. See [event counters](resource_limits_EN.md#threshold-alerts-and-oom-notifications). |

Group queries include descendants. Nested events preserve group_path at occurrence, so reparenting leaves history intact. Older records match by group.

History is newest first by insertion order. The server discards events past resource_history_ttl and filters within the most recent resource_history_limit records across the instance. Defaults are 256 records with no expiry. Queries never clear or acknowledge alerts.

### 9. Prometheus scraping

Set `resource_prometheus = 1` in main.cf and send `GET /metrics` to the existing address without a body or cmd. Success returns HTTP 200 with `text/plain; version=0.0.4; charset=utf-8`. Metrics export is disabled in the daemon by default. JSON commands remain unchanged. See [metrics, labels and scrape configuration](resource_limits_EN.md#prometheus-metrics).

### 10. Adjust and reset runtime limits

POST with matching URL and JSON cmd. Choose exactly one globally unique group, absolute service configuration path or positive integer pid of an isolated worker. Changes apply only at the selected level. Children inherit constraints without recursive writes.

| URL | JSON request body |
|---|---|
| `/?cmd=resource_set` | `{"cmd":"resource_set","data":{"group":"mail_read","limits":{"cpu_percent":150,"memory_max":"512M"}}}` |
| `/?cmd=resource_set` | `{"cmd":"resource_set","data":{"path":"/opt/acl-master/conf/service/imap.cf","limits":{"tasks_max":96}}}` |
| `/?cmd=resource_set` | `{"cmd":"resource_set","data":{"pid":1234,"limits":{"cpu_percent":50}}}` |
| `/?cmd=resource_reset` | `{"cmd":"resource_reset","data":{"pid":1234}}` |

resource_set requires a nonempty limits object keyed by limit suffix. Use numbers or strings and "yes" or "no" for switches. resource_reset omits limits and by default restores the target’s loaded limits. Default overrides last for the current binding. See [runtime limits](resource_limits_EN.md#change-runtime-limits-without-restarting).

Responses retain status, msg, timestamp and data. Success returns 200 with one resource_stat row and runtime_override=1 when overridden. Invalid requests return 400, missing targets 404, unavailable bindings or controllers and hard limits below usage 409, and kernel write failures 500. Check msg for rollback results. Errors have an empty data array.

### 11. Quota policies and audit

Use POST and the existing response format. New fields are optional. Supply mode, ttl and reason alongside limits inside data. The ttl is 1–31536000 whole seconds. The reason may use up to 256 bytes. resource_set defaults to temporary or timed when only ttl is specified. Only groups and services support permanent. resource_reset accepts a single layer or defaults to all and rejects ttl and limits.

| URL | Sample JSON request body |
|---|---|
| `/?cmd=resource_set` | `{"cmd":"resource_set","data":{"group":"mail_read","mode":"permanent","reason":"capacity-321","limits":{"memory_max":"768M"}}}` |
| `/?cmd=resource_set` | `{"cmd":"resource_set","data":{"path":"/opt/acl-master/conf/service/imap.cf","mode":"timed","ttl":3600,"limits":{"cpu_percent":150}}}` |
| `/?cmd=resource_reset` | `{"cmd":"resource_reset","data":{"group":"mail_read","mode":"timed","reason":"peak-ended"}}` |
| `/?cmd=resource_overrides` | `{"cmd":"resource_overrides","data":{}}` |
| `/?cmd=resource_audit` | `{"cmd":"resource_audit","data":{"pid":1234}}` |

Both queries accept an empty object or one exact group, path or pid filter. No records return 200 and an empty array. resource_overrides returns target, permanent, temporary, timed, expires_at and pending_restore. resource_audit returns timestamp, target, conf, action, mode, source, reason, request, before, after, expires_at, status and msg. Times are Unix seconds. See [policy precedence, retries and storage](resource_limits_EN.md#policy-persistence-expiry-and-audit).

### 12. Live group management and service migration

On Linux, a top-level online_groups value of 1 in resource_list indicates support for the following POST requests.
Use the local Unix management socket as root or with the same effective UID as acl_master.
The command in `/?cmd=COMMAND` must match the JSON cmd.

```json
{"cmd":"resource_group_create","data":{"group":"mail","cpu_percent":200}}
{"cmd":"resource_group_create","data":{"group":"smtp","parent":"mail","memory_max":"256M"}}
{"cmd":"resource_group_update","data":{"group":"smtp","memory_max":"320M","alert_memory_percent":85}}
{"cmd":"resource_migrate_check","data":{"path":"/opt/acl/conf/service/smtp.cf","group":"smtp"}}
{"cmd":"resource_service_move","data":{"path":"/opt/acl/conf/service/smtp.cf","group":"smtp"}}
{"cmd":"resource_service_move","data":{"path":"/opt/acl/conf/service/smtp.cf","group":"-"}}
{"cmd":"resource_group_delete","data":{"group":"smtp"}}
```

Use field names without the resource_ prefix. Create and update also accept a complete group file in content instead of individual fields.
Optional file must match the known configuration path resolved from the group directory and name. Arbitrary destinations are forbidden.
Update, delete and service migration accept the revision read by master_web. A changed revision returns 409.
Supply the full path of a service in this instance. A destination of `-` removes group membership. Avoid naming a group with a single hyphen.
Preflight checks move no processes, commit no files and reserve no capacity. Responses contain status, msg, timestamp and a data array.
Success returns 200, insufficient permissions 403 and conflicts or insufficient resources 409. If application or rollback fails, inspect msg and actual membership.
Verify limits with resource_stat and results with resource_audit.

### 13. Subtree and batch migration

Linux instances reporting batch_moves=1 in resource_list support these commands. Use the permissions, socket and POST
format from section 12. The first two rows show preflight and execution. Preflight reserves no resources.
A batch accepts up to 32 unique absolute service paths. Exclude services already in the destination.

```json
{"cmd":"resource_group_move","data":{"group":"read","parent":"storage","check":1}}
{"cmd":"resource_group_move","data":{"group":"read","parent":"storage"}}
{"cmd":"resource_group_move","data":{"group":"read","parent":"-"}}
{"cmd":"resource_service_batch","data":{"group":"read","paths":["/opt/acl/conf/service/a.cf","/opt/acl/conf/service/b.cf"],"check":1}}
{"cmd":"resource_service_batch","data":{"group":"read","paths":["/opt/acl/conf/service/a.cf","/opt/acl/conf/service/b.cf"]}}
{"cmd":"resource_audit","data":{"transaction":"1798427456-1492546-4"}}
```

Set parent to `-` to promote a group to the root or group to `-` to remove batch members from their groups.
You can also supply path0, path1 and so on with corresponding revision0, revision1 fields for concurrency checks.
Subtree moves accept the source group file revision. resource_group_update still updates group configuration only.
Every request returns a distinct transaction. The initial 102 audit and final status share this ID.
The request records affected service paths and membership. Before and after record group paths. Recovery on restart writes
migration_recovery. Migration records share the 256 most recent resource audit entries.
