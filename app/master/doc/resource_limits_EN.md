# Resource groups and service limits in acl_master

[简体中文](resource_limits.md) | **English**

Each full configuration path identifies one service with at most one direct group. Group budgets cover direct services and all subgroups. Service budgets cover every worker started from the file and its descendants. All ancestor caps apply simultaneously. Unconfigured services keep their startup behavior. acl_master stays outside workload cgroups.

## Quick setup

Specify a separate group directory in main.cf outside service scan paths. Each regular file ending in lowercase .cf or .conf defines one group. Scanning skips subdirectories and file symlinks.

```ini
resource_group_directory = /opt/acl-master/conf/resource
# Optional, defaults to /sys/fs/cgroup. Create it and enable controllers first.
# resource_cgroup_root = /sys/fs/cgroup/acl-services
```

Define a group in /opt/acl-master/conf/resource/mail.cf. Names are case-sensitive, 1–128 ASCII letters, digits, underscores, hyphens or dots, without a leading dot.

```ini
resource_group = mail_read
resource_cpu_percent = 200
resource_memory_high = 576M
resource_memory_max = 640M
resource_memory_swap_max = 0
resource_tasks_max = 384
```

Append these settings to imap.cf, keeping its command, listener, user and process count.

```ini
master_resource_group = mail_read
master_cpu_percent = 150
master_memory_max = 320M
master_tasks_max = 192
```

Join the same group in userdb.cf. A higher weight increases its CPU share under contention.

```ini
master_resource_group = mail_read
master_cpu_weight = 400
```

Two imap.cf workers together get 150% CPU and 320 MiB. With userdb.cf the group still gets at most 200% and 640 MiB. Individual caps can sum above group capacity. Set only master_resource_group to share a budget. Standalone limits such as master_memory_max work without a group directory.

## Nested groups

Keep one file per group in resource_group_directory. Optional `resource_parent` names the parent. Omit it for a root with existing names, service settings and cgroup paths unchanged. File order and subdirectories are unnecessary.

The example shares one budget across mail reads and delivery. Save each group separately. Service snippets show additions only.

```ini
# mail.cf
resource_group = mail
resource_cpu_percent = 300
resource_memory_max = 2G
resource_tasks_max = 512
resource_alert_memory_percent = 85
resource_alert_oom = yes
```

```ini
# read.cf
resource_group = read
resource_parent = mail
resource_cpu_percent = 200
resource_memory_max = 1536M
resource_alert_memory_percent = 80
resource_alert_oom = yes
```

```ini
# imap_pool.cf
resource_group = imap_pool
resource_parent = read
resource_cpu_percent = 150
resource_memory_max = 1G
resource_alert_oom = yes
```

```ini
# send.cf
resource_group = send
resource_parent = mail
resource_cpu_percent = 150
resource_memory_max = 1G
```

```ini
# imap.cf in the service directory
master_resource_group = imap_pool
master_memory_max = 768M
master_alert_oom = yes
```

```text
mail                       300%    2 GiB
├── read                   200%    1.5 GiB
│   └── imap_pool          150%    1 GiB
│       └── imap.cf                768 MiB
└── send                   150%    1 GiB
```

- Names must be unique per instance. Each group has at most one parent. Depth starts at 1 and ends at 16, excluding instance and service directories. Missing parents, invalid names, cycles and excessive depth fail validation. Affected running services keep their last valid bindings on reload. Valid branches continue.
- Any level can contain services and subgroups. Each service occupies a separate `service-*` leaf. Unused groups appear inactive and materialize on first binding. Parents reserve no shares. Here read and send share three logical CPUs despite individual caps totaling 3.5.
- Queries show local limits, utilization and thresholds. Ancestors still constrain locally uncapped nodes. Configure alerts and destinations separately on shared ancestors. OOM selects within the triggering subtree. Group kills can span branches. Use local_oom to locate the trigger and service oom_kill to identify victims.
- After editing resource_parent send SIGHUP to the daemon. New workers use the new path. Old workers remain constrained by their original branch until exit. Service configuration paths stay unchanged. Crash recovery scans trusted groups recursively, recognizes survivors across levels and removes empty directories bottom up.
- `master_ctl resource_stat mail` returns the entire mail subtree. `master_ctl resource_alerts read` and `master_ctl resource_history read` include read and descendants. Query by group name or absolute service path. Tables show full group paths. The group fields `services` and `proc_total` include descendants. direct_services counts immediate members. Readings come directly from the kernel. Never add parent and child usage.
- Nested events preserve group_path at occurrence, e.g. mail/read/imap_pool. Reparenting leaves history intact. Older events match only the stored group. Parents and children can count the same OOM independently.

## Configuration keys

Prefix each suffix with `resource_` in group files and `master_` in services. Specify keys once. Remove unused fields. Zero has field-specific semantics.

| Suffix | Meaning | cgroup v2 file |
|---|---|---|
| cpu_percent | Positive with up to two decimals. 100 is one logical CPU. Higher values allowed | cpu.max |
| cpu_period_us | Period 1000–1000000 µs, default 100000 | cpu.max |
| cpu_burst_us | Burst allowance up to period quota, default 0. Nonzero requires kernel support | cpu.max.burst |
| cpu_weight | Peer weight 1–10000, default 100 | cpu.weight |
| memory_max | Positive hard cap. Reaching it may cause OOM | memory.max |
| memory_high | Reclaim and throttling threshold at or below local hard cap | memory.high |
| memory_swap_max | Swap ceiling. Zero disables swap | memory.swap.max |
| memory_low / memory_min | Best-effort and hard protection subject to ancestor settings | memory.low / memory.min |
| memory_oom_group | yes or no, default no. Enabling group kills broadens potential victims | memory.oom.group |
| tasks_max | Positive process and thread count. master_maxproc still controls worker count | pids.max |

Use integer bytes or binary sizes such as 128K, 256M, 2G, 128KiB, 256MiB or 2GiB. cpu_period_us and cpu_burst_us require local cpu_percent. Multiply percentage by period, divide by 100 and round down. Quota must reach 1000 µs.

Services also accept `master_cpu_affinity = 0,2-4`. CPU IDs must be unique, allowed by the daemon and below the compiled CPU_SETSIZE. Affinity alone creates no cgroup. Continue using `master_envs = GOMAXPROCS|1,GOMEMLIMIT|100MiB` for runtime settings such as Go limits.

## Per-worker limits

Use `master_` for totals and `master_worker_` with the same suffix for each worker. Here one worker can use 80% of one CPU and 192 MiB. Combined caps are 120% and 320 MiB. Ancestor caps still apply. Limits reserve no capacity.

```ini
master_cpu_percent = 120
master_memory_max = 320M
master_tasks_max = 96
master_worker_cpu_percent = 80
master_worker_memory_max = 192M
master_worker_tasks_max = 64
master_worker_alert_cpu_percent = 90
master_worker_alert_memory_percent = 80
master_worker_alert_tasks_percent = 90
master_worker_alert_oom = yes
master_alert_oom = yes
```

- Default `master_resource_scope = service` preserves existing directories, rows and labels without worker limits or OOM monitoring. Worker-only limits are allowed. Alternatively `master_resource_scope = process` applies existing `master_` limits and alerts per worker. It requires a limit and excludes `master_worker_` limits.
- Create a dedicated `service-…/worker-…` directory before worker startup. Threads and descendants share its budget. Task limits constrain fork and thread creation. master_maxproc controls worker count. Affinity and OOM scores follow service settings. Surviving descendants keep the directory and count toward service usage until it empties.
- For a conventional reload changing worker isolation in the same directory, stop the service, wait for exit and restart. A direct reload changing levels is rejected and keeps the previous binding. At unchanged levels service caps update immediately. New workers, including OOM replacements, get new directories, counters, limits and alerts.
- Worker alerts use individual caps. Override service notification defaults with `master_worker_alert_notify_addr` and `master_worker_alert_notify_recipients`. Outer form pid remains 0. The info field includes `scope=worker` and `worker_pid=1234`. Forwarded master_monitor JSON uses kind worker and the process number in pid.
- Full service paths return the service and its workers. Groups include workers in the subtree. Query a PID as below. Live rows disappear on exit. History follows retention rules. Check conf and timestamp for reused PIDs.

```sh
master_ctl resource_stat pid:1234
master_ctl resource_alerts pid:1234
master_ctl resource_history pid:1234
```

## Change runtime limits without restarting

On Linux cgroup v2 use `resource_set` for one bound group, service or isolated worker. It sends no signals, moves no processes and leaves configuration files unchanged. Restrict write-capable sockets and networks to trusted administrators.

```sh
# Exact group name at any depth
master_ctl resource_set mail_read cpu_percent=150 memory_max=512M

# Full path selects the shared service budget
master_ctl resource_set /opt/acl-master/conf/service/imap.cf cpu_percent=100 tasks_max=96

# Adjust only the current worker
master_ctl resource_set pid:1234 cpu_percent=50 memory_max=160M
master_ctl -j resource_stat pid:1234

# Restore each target’s loaded configuration
master_ctl resource_reset pid:1234
master_ctl resource_reset /opt/acl-master/conf/service/imap.cf
master_ctl resource_reset mail_read
```

- Interactive mode, `-a resource_set -g GROUP`, `-a resource_set -f ABSOLUTE_PATH`, JSON and corresponding resource_reset operations are supported. Writes cannot be polled. Verify PID ownership first because PIDs can be reused.
- Use limit suffixes. Only specified fields change. cpu_percent alone preserves period. Include cpu_percent when changing cpu_period_us. Burst and memory high thresholds are validated against merged limits. Membership, worker isolation, affinity, OOM scores and alert policies stay unchanged.
- Controllers must be enabled. Unbound services, empty groups and workers without individual directories cannot be adjusted directly. Group budgets cover the subtree. Ancestors may throttle increased child budgets. Legacy service-only configurations work.
- Success returns current details. `runtime_override=1` indicates an override. Alerts and Prometheus use live kernel limits. Allow a new sampling window for CPU rates and consecutive alerts. Counters continue.
- `resource_reset` by default removes all runtime changes using the last loaded configuration without rereading disk. Temporary values may disappear on binding release, reload or restart. Worker overrides expire on exit. Replacements inherit defaults without clearing shared service adjustments. Use mode=permanent for lasting changes.
- Set and reset reject hard caps below current memory, swap or task usage. Leave room for allocations between checks and writes. Changing memory_high may cause reclaim and latency. Multiple fields undergo validation then sequential writes. Kernel rejection triggers reverse rollback without cross-file atomicity. Check resource_stat immediately after rollback failure.
- From app/master in an isolated Linux VM run `sudo python3 -B tests/resource_live.py daemon/acl_master tools/master_ctl/master_ctl` for hierarchical throttling, stable PIDs, resets, errors and worker replacement.

## Policy persistence, expiry and audit

resource_set defaults to temporary. Put options after the absolute service path or globally unique group name alongside limit fields. No main.cf or service edits are needed.

| Mode | Lifetime | Targets |
|---|---|---|
| temporary | Current binding until reload or daemon restart | Groups, services, isolated workers |
| permanent | Stored in instance queue and reapplied after reload, service recreation or restart | Groups and services |
| timed | Requires ttl of 1–31536000 seconds. Specifying ttl alone selects this mode | Groups, services, isolated workers |

```sh
# Persist a shared cap and record the reason
master_ctl resource_set mail_read mode=permanent memory_max=768M reason=capacity-321
# Raise limits for a one-hour peak
master_ctl resource_set mail_read ttl=3600 memory_max=1G reason=peak
# Limit one worker for ten minutes
master_ctl resource_set pid:1234 mode=timed ttl=600 cpu_percent=30
# Inspect all or selected overrides and live kernel limits
master_ctl resource_overrides
master_ctl -j resource_overrides mail_read
master_ctl resource_stat mail_read
# Cancel the timed layer early and keep permanent settings
master_ctl resource_reset mail_read mode=timed reason=peak-ended
# Inspect recent group and service changes
master_ctl resource_audit mail_read
master_ctl -j resource_audit /opt/acl-master/conf/service/imap.cf
# Remove all overrides for one target and restore configuration
master_ctl resource_reset mail_read
```

- Merge base, permanent, temporary and timed fields in order. Later values win. Repeated writes change only supplied keys. Each target has one timed layer. A new ttl changes its entire deadline. Expiry exposes remaining temporary or permanent settings. Ancestors always constrain usage.
- Use resource_reset with mode=temporary, permanent or timed for one layer. Omitting mode or choosing all clears all overrides. Offline targets can be reset by saved identifier. Check stale policies before reusing names or paths. Temporary and timed worker limits expire on exit. PID reuse prevents permanent PID policies.
- resource_overrides returns key=value strings per layer and expires_at in Unix seconds, 0 for none. override_mode identifies the highest active layer. Verify kernel results with resource_stat. Group and service deadlines include downtime. Elapsed time checks mitigate backward clock changes. Retries use monotonic time. Expiry checks run roughly every second. Unsafe reductions retain current limits, set pending_restore to 1 and retry about every five seconds. Free memory, swap or tasks or review underlying limits.
- resource_audit filters the newest 256 instance-wide operations by exact target, newest first. It includes sets, resets, expiry, failures and retries. source records socket UID and PID, network peer or timer. Keep caller-supplied reason within 256 bytes and omit secrets. before and after use control filenames, CPU quota and period in microseconds and memory in bytes. Missing fields are unspecified. Use resource_stat for rounded results.
- `queue_directory/resource-policy.state` stores permanent and timed policies and audit records with mode 0600. Audit never restores temporary or PID policies. Give each instance a separate trusted queue directory. Snapshots use temporary files, sync and atomic replacement. Write failure attempts kernel rollback and returns 500. Unsaved failures may exist only in memory and logs. Untrusted or corrupt state at startup logs an error, uses base settings and disables adjustments. Repair storage and restart. Kernel and disk writes lack shared atomicity. Archive separately for long retention.
- Run `sudo python3 -B tests/resource_policy.py daemon/acl_master tools/master_ctl/master_ctl` in isolated Linux for clean and crash restarts, offline expiry, blocked memory restoration, retries, audit and storage faults.

## OOM victim selection within a group

Set `master_oom_score_adj` or its alias `oom_score_adj` exclusively in service files. Both example services join mail_read with default `resource_memory_oom_group = no`.

```ini
# imap.cf, prefer termination under memory pressure
master_resource_group = mail_read
master_oom_score_adj = 500
```

```ini
# userdb.cf, favor authentication availability
master_resource_group = mail_read
master_oom_score_adj = -500
```

- Integers −1000 to 1000. Positive values increase selection probability and negative values decrease it. Memory usage and other factors prevent guaranteed ordering. −1000 excludes a process. Excluding every member may prevent reclaim on exhaustion.
- Omission inherits the daemon value. Explicit zero resets the adjustment. Each worker writes /proc/self/oom_score_adj before dropping privileges and exec on startup and replacement. Restart affected workers and verify /proc/PID/oom_score_adj.
- Lower scores may require CAP_SYS_RESOURCE. Write failure logs an error and aborts startup. This service-only field alone creates no cgroup and also affects system OOM.
- A service hitting its own cap confines selection to that service. Ordinary negative scores cannot prevent collateral group kills. Use separate groups for strict isolation.

See [proc OOM scores](https://docs.kernel.org/filesystems/proc.html) and the [cgroup v2 memory controller](https://docs.kernel.org/admin-guide/cgroup-v2.html#memory).

## Deployment, reload and troubleshooting

- Use Linux cgroup v2 and a trusted parent with rights to create directories, write controls and migrate workers. Set resource_cgroup_root within the delegated systemd or container subtree to preserve upstream limits. Deny workload users control writes and migration rights.
- Verify cpu, memory and pids in parent cgroup.subtree_control. The daemon enables required controllers only within its instance directory and descendants. Locate services via `resource: FULL_CONFIG_PATH -> CGROUP_PATH` in logs or /proc/PID/cgroup. Inspect cpu.stat, memory.current, memory.events and pids.current.
- Instance directories derive from daemon configuration directories, service directories from full configuration paths. Start with absolute paths. Group directories use group-NAME. Each worker joins its service or dedicated leaf before dropping privileges and exec, including crash replacements. Required limit failures block startup. Unrestricted legacy services still run outside Linux.
- After editing main or group files send SIGHUP to **the acl_master daemon** to rescan. Existing restart logic may replace workers. Signaling children alone skips group files. Same-path service and group changes affect old workers immediately. When changing groups via reload, new workers join the destination while old ones remain until exit.
- Duplicate or unknown groups, invalid numbers or preparation failures log errors and preserve affected running services. Loading is per service without directory-wide atomicity. Failed writes trigger attempted restoration. Reduce memory usage before reloading a lower cap and allow headroom for concurrent allocations.
- Empty directories are removed when possible. Surviving descendants retain directories and limits for later cleanup.

## Recovery after daemon failure

Linux defaults to preserving survivors and blocking duplicate starts by path. These main.cf defaults apply at next startup. SIGHUP never runs active termination policies.

```ini
resource_orphan_policy = refuse
resource_orphan_timeout = 10
resource_cleanup_interval = 60
```

| Policy | Survivors at startup |
|---|---|
| refuse | Warn and skip affected services. Start others normally |
| terminate | Send SIGTERM to identified survivors and block duplicate starts if any remain after timeout |
| kill | Run terminate, then SIGKILL processes still in the original service cgroup. Wait one more second and skip services with survivors |
| ignore | Warn and allow startup. Unsupervised survivors may duplicate work, conflict on ports or share updated caps |

Both times range from 0 to 86400 seconds. All services share the timeout. A zero cleanup interval disables periodic retries but preserves startup and release cleanup.

1. Keep absolute daemon configuration paths, resource_cgroup_root and service paths stable. Startup locks the queue directory and additionally locks the configuration directory for cgroup instances. Scans cover only instance service directories passing naming, owner and permission checks. Keep unrelated tasks out. Termination policies include survivors of deleted configurations.
2. The populated field in cgroup.events indicates occupancy. Original paths still match after group changes or limit removal. Active signaling requires pidfd support and permissions. Membership is rechecked before signaling. Uncertain or unkillable processes are preserved and duplicate startup blocked. Services outside cgroups are excluded.
3. Re-registered services reuse directories. Cleanup removes unreferenced service directories before empty groups and instance directories. A timer retries failures. Cleanup neither kills nor adopts workers. After verifying survivors have exited, start skipped services or send SIGHUP to the daemon.

Optionally set `master_parent_death_signal = TERM` in the service .cf. Default `none` preserves behavior. TERM allows handlers to exit and KILL forces termination. This works independently. After dropping privileges and before exec, the worker sets [PR_SET_PDEATHSIG](https://man7.org/linux/man-pages/man2/PR_SET_PDEATHSIG.2const.html) and rechecks the parent PID. Normal parent exit also triggers it. Forked children do not inherit it. Later credential changes or privileged executables can clear it.

## Usage statistics and monitoring

Use the existing master_ctl endpoint. Select an instance with `-s /path/to/master.sock` or `-s host:port`.

```sh
master_ctl resource_list
master_ctl resource_stat mail_read
master_ctl resource_stat /opt/acl-master/conf/service/imap.cf
master_ctl -a resource_stat -g mail_read
master_ctl -a resource_stat -f /opt/acl-master/conf/service/imap.cf -j
master_ctl -w 2 resource_list
```

Interactively enter resource_list or resource_stat followed by a group name or absolute path for details. CLI `-j` emits JSON. `-w SECONDS` repeats until Ctrl+C. Together they produce one object per line. Query failures exit nonzero. See the [protocol](protocol_EN.md#7-monitor-groups-and-services).

Managed services expose available kernel metrics without changes. Statistics alone enable no extra controllers by default. Add `resource_monitor_all = 1` to main.cf and reload to request delegated cpu, memory, pids and io within managed instance and group directories. This leaves the system root untouched and creates no cgroups for unmanaged services. Turning it off stops activation without disabling existing controllers.

**Reading results**

- active means bound and accessible. inactive means a group has no registered services. unmanaged means no service cgroup, for example affinity or OOM scores alone. unavailable means inaccessible. Unbound rows contain identity, state and process metadata only.
- `max` indicates no local cap. Ancestors still apply. Missing or null JSON and table dashes indicate unavailable readings. Group values come from the parent cgroup and may include exiting processes. Avoid adding children. proc_total counts directly managed workers. tasks_current includes threads and descendants.
- CPU sampling runs about once a second in the event loop. The first sample lacks rates. Clients share a window. cpu_usage_percent uses 100% per logical CPU and may briefly exceed quota. cpu_throttled_percent measures throttled periods and is null without new periods. sample_usec reports actual duration. Other metrics are read on demand without cross-file atomicity.
- Counters last until cgroup deletion. Reused service directories retain counters across worker restarts. New worker directories start fresh. Queries follow new bindings after moves. Current values and cumulative counters provide no persistent time series.

| Metric | Meaning |
|---|---|
| cpu_limit_percent, cpu_period_us, cpu_burst_us, cpu_weight | Local CPU cap, period and burst in microseconds, scheduling weight |
| cpu_usage_usec, cpu_user_usec, cpu_system_usec | Cumulative total, user and kernel CPU microseconds |
| cpu_periods, cpu_throttled_count, cpu_throttled_usec | Periods, throttled periods and throttled microseconds |
| memory_current, memory_max, memory_peak, memory_high | Current, hard cap, peak and reclaim threshold in API bytes or table MiB |
| memory_usage_percent | Current usage as percentage of finite local cap |
| memory_swap_current, memory_swap_max | Swap use and cap in bytes |
| memory_high_events, memory_max_events | High and max events in memory.events |
| oom, oom_kill, oom_group_kill | OOM, kills and group kills from memory.events, normally including descendants |
| local_oom, local_oom_kill, local_oom_group_kill | Local memory.events.local counters distinguish the triggering group from the victim service |
| oom_score_adj | Configured adjustment, null if omitted. Verify inherited values in /proc/PID/oom_score_adj |
| tasks_current, tasks_max, tasks_max_events | Tasks, cap and cap hits from each pids.events. Some kernels record ancestor denials at the forking leaf |
| io_read_bytes, io_write_bytes, io_read_ops, io_write_ops | Read and write bytes and operations summed across io.stat devices |
| {cpu,memory,io}_pressure_{some,full}_{avg10,avg60,avg300,total_usec} | Kernel PSI percentages over 10, 60 and 300 seconds and cumulative microseconds where available |

## Threshold alerts and OOM notifications

Off by default with no changes required to existing configurations, clients or HTTP requests. The daemon sampling timer evaluates alerts independently of master_ctl. Configure groups and services separately without inheritance. Append these examples to mail.cf and imap.cf with all three limits already set.

Group file mail.cf

```ini
resource_alert_cpu_percent = 80
resource_alert_memory_percent = 85
resource_alert_tasks_percent = 90
resource_alert_oom = yes
resource_alert_notify_addr = /run/acl-master/resource-alert.sock
resource_alert_notify_recipients = ops@example.com
```

Service file imap.cf

```ini
master_alert_cpu_percent = 90
master_alert_memory_percent = 80
master_alert_tasks_percent = 90
master_alert_oom = yes
master_alert_notify_addr = /run/acl-master/resource-alert.sock
master_alert_notify_recipients = mail@example.com
```

- Set three integer thresholds from 1 to 100. Omit or set 0 to disable. Each enabled threshold requires its local cpu_percent, memory_max or tasks_max. CPU uses a fraction of local quota, so 80 on 200 means 1.6 CPUs. Memory and tasks use current values divided by local hard caps. Threads count.
- Samples occur about once per second. Two consecutive samples at or above threshold send high once. Two below send recovered. Failed reads break the sequence without recovery. Changing a threshold on reload restarts evaluation. Disabling sends no recovery.
- alert_oom accepts yes or no, default no. Enabling it alone requires memory and creates a managed service cgroup. Initial binding records baseline counters. Subsequent windows combine increases into one notification. SIGKILL alone never implies OOM. Restart skips offline events.
- Multiple levels may report the same OOM. Group and service memory.events normally include descendants. oom_delta, oom_kill_delta and oom_group_kill_delta count OOM, victims and group kills. local_oom_delta counts local triggers only, or −1 on parents lacking memory.events.local. Cross-check resource_stat for timing differences.
- The daemon always logs events. Set alert_notify_addr for asynchronous delivery via the existing pool to a Unix stream path or host:port. Prefer a restricted Unix socket. alert_notify_recipients passes recipients only, default `admin@root.domain`. The receiver forwards mail or other messages. Delivery failure or a queue reaching 256 logs an error without persistent retries.
- Keep master_notify_addr and master_notify_recipients for exit notifications. Older master_monitor versions classify all monitor.sock messages as service_dead. Avoid routing resource alerts to them.

Each connection sends one CRLF-terminated URL-encoded form line without acknowledgment. Fields are path, conf, ver, pid, rcpt and info. pid 0 indicates a cgroup event. Group path is acl_master, service path the executable and conf the corresponding configuration file. Parse by name regardless of order. Decoded info examples follow. Ungrouped services have empty group.

```text
resource scope=service group=mail_read event=high metric=memory usage_percent=82.10 threshold_percent=80
resource scope=service group=mail_read event=recovered metric=memory usage_percent=64.20 threshold_percent=80
resource scope=group group=mail_read event=oom oom_delta=1 oom_kill_delta=1 oom_group_kill_delta=0 local_oom_delta=1
```

## Receiving and managing events with master_monitor

Upgrade master_monitor first. Point group and service alert_notify_addr at its Unix stream socket or TCP address, e.g. /opt/soft/acl-master/var/public/monitor.sock. It can share the process death address. Existing receivers need no changes.

The updated receiver identifies resource alerts by pid 0 and info beginning with resource, logs resource_alert and continues reporting process deaths to guard_manager. Optionally set a separate forwarding address in the master_monitor.cf service block.

```ini
resource_guard_manager = 127.0.0.1:8391
```

The endpoint must accept guard_report JSON via UDP for short messages and TCP IPC from 1460 bytes. Fields include cmd (resource_alert), timestamp (receipt), kind, group, event, conf, path, rcpt and info. Without an address the receiver only logs. Avoid legacy service_guard endpoints supporting only service_dead.

### Query active alerts and history

```sh
master_ctl resource_alerts
master_ctl -w 2 resource_alerts mail_read
master_ctl resource_history
master_ctl resource_history /opt/acl-master/conf/service/imap.cf
master_ctl -j -a resource_history -g mail_read
master_ctl -j -a resource_alerts -f /opt/acl-master/conf/service/imap.cf
```

Both commands work interactively. Groups include descendants and their services. Paths include the service and its workers. Active rows show confirmed outstanding threshold alerts with their start times. Recovery removes them. Disabling policies or releasing bindings clears state without synthetic recoveries. OOM only enters history. See the [management protocol](protocol_EN.md#8-resource-alerts-and-event-history).

### Storage and recovery

acl_master records high, recovered and oom before delivery independently of master_monitor availability. Exit notifications remain separate from resource history.

Optional main.cf defaults follow. Existing configurations need no changes.

```ini
resource_history_limit = 256
resource_history_ttl = 0
```

- resource_history_limit allows 1–10000 records across the instance. Select newest valid records by write order before filtering by group or path.
- resource_history_ttl sets retention. Zero disables age expiry. Positive integers are seconds with optional lowercase s, m, h or d, e.g. 7d for seven days. Maximum 2147483647 seconds. Events disappear from queries at expiry without affecting active alerts.
- Both constraints apply. With 2000 and 7d, queries return at most 2000 events from the last week. SIGHUP updates both. Invalid settings log a warning and retain the previous valid pair or startup defaults.
- Each instance creates resource-alerts.jsonl and previous generation .1 under queue_directory as needed with mode 0600. Each generation holds at most the configured count, together up to twice that during rotation. Startup and reload trim both files. Reducing retention may permanently delete older records. With age expiry, cleanup runs every TTL or 60 seconds, whichever is shorter, even without events. It uses same-directory temporary files and atomic replacement.
- Restart restores history from disk and reconfirms active state by sampling. Write failures preserve in-memory records and log warnings. Later writes attempt to rewrite that generation without guarantee. No per-event fsync means power loss can drop recent writes. Use a reliable writable local queue.

## Prometheus metrics

Enable read-only scraping in main.cf. The daemon defaults resource_prometheus to 0. Reload is supported. No extra listener or alerts are needed.

```ini
resource_prometheus = 1
# Optional, request delegated controllers for more complete metrics
# resource_monitor_all = 1
```

Scraping shares manage_addr with service control. Metrics include configuration paths. Preserve access restrictions. For remote scraping proxy only GET /metrics and reject management commands. Keep the full endpoint private. Verify locally via Unix socket.

```sh
curl --unix-socket /opt/soft/acl-master/var/public/master.sock http://localhost/metrics
```

If already listening at 127.0.0.1:8399, add this local scrape to prometheus.yml. Changing resource_prometheus alone leaves listeners unchanged.

```yaml
scrape_configs:
  - job_name: acl_master
    metrics_path: /metrics
    scrape_interval: 15s
    static_configs:
      - targets: ['127.0.0.1:8399']
```

Nested groups and their services add group_path. Existing root and direct service series retain their labels. `acl_master_resource_group_depth{group="imap_pool",parent_group="read",group_path="mail/read/imap_pool"} 3` reports depth. Root parent_group is empty. Query the parent by name for subtree usage. The examples select direct children of mail and service memory within nested mail groups.

```promql
acl_master_resource_group_depth{parent_group="mail"}
acl_master_resource_memory_usage_bytes{kind="service",group_path=~"mail/.+"}
```

All metrics start with acl_master_resource_. Label kind is group, service or worker. Only workers have pid. Frequent replacements increase series count. Filter kind="service" for service totals. group names the group and conf gives the full service path. Empty conf on groups or group on standalone services may disappear. Parent values include children. Avoid double counting. Missing controllers, incomplete windows and max limits omit corresponding numbers. Unmanaged services retain identity and worker count.

| Metric suffix | Meaning |
|---|---|
| info, workers, services, direct_services, active_alerts | Identity with state, workers, subtree services, direct services and local active threshold alerts |
| cpu_usage_cores, cpu_limit_cores, cpu_throttled_ratio | Cores used in the latest window, finite local quota and throttled period fraction |
| cpu_usage_seconds_total, cpu_user_seconds_total, cpu_system_seconds_total | Cumulative CPU seconds |
| cpu_periods_total, cpu_throttled_periods_total, cpu_throttled_seconds_total | Scheduling periods, throttled periods and throttled seconds |
| memory_usage_bytes, memory_limit_bytes, memory_high_bytes, memory_peak_bytes, memory_usage_ratio | Current memory, cap, reclaim threshold, peak and local cap utilization |
| swap_usage_bytes, swap_limit_bytes | Current swap and limit |
| memory_high_events_total, memory_limit_events_total | Memory high and max events |
| oom_events_total, oom_kills_total, oom_group_kills_total | memory.events counters. The local_ prefix restricts them to this level |
| tasks, tasks_limit, tasks_limit_events_total | Tasks, cap and limit hits |
| io_read_bytes_total, io_written_bytes_total, io_reads_total, io_writes_total | Block device bytes and operations read and written |
| pressure_stall_seconds_total | Cumulative PSI stall seconds by resource (cpu, memory or io) and mode (some or full) |

Metrics ending in _total are counters that may reset on cgroup recreation. Others are gauges. Scrapes reuse snapshots without changing CPU windows. PromQL examples show service memory percentage, group CPU cores and per-service OOM kills over five minutes.

```promql
100 * acl_master_resource_memory_usage_ratio{kind="service"}
100 * acl_master_resource_memory_usage_ratio{kind="worker",pid="1234"}
rate(acl_master_resource_cpu_usage_seconds_total{kind="group"}[5m])
increase(acl_master_resource_local_oom_kills_total{kind="service"}[5m])
```

## Integration tests

Build acl_master in isolated Linux with writable cgroup v2, enabled cpu, memory and pids and support for cpu.max.burst and memory.swap.max. Run from the repository root.

```sh
sudo python3 app/master/tests/resource_limits.py app/master/daemon/acl_master
sudo python3 -B app/master/tests/resource_stats.py app/master/daemon/acl_master app/master/tools/master_ctl/master_ctl
```

Temporary configurations, a separate daemon and brief CPU loads test duplicate filenames, multiple workers, shared limits, throttling, respawn, invalid configuration protection, moves, removal and cleanup.

### Nested groups

Run only in an isolated Linux VM. Tests cover concurrent throttling, real OOM, live reparenting, invalid topology, historical membership, forced daemon termination and recursive cleanup. The final three optional arguments add metrics validation, live PromQL and master_monitor forwarding.

```sh
sudo python3 -B app/master/tests/resource_nested.py app/master/daemon/acl_master app/master/tools/master_ctl/master_ctl /usr/bin/promtool /usr/bin/prometheus app/master/tools/master_monitor/master_monitor
```

### Recovery after kill -9

Use an isolated Linux VM with pidfd support. The script kills only its own temporary daemon and keeps a second instance as a control. It checks all four recovery policies, duplicate prevention, parent death signals, privilege drops, reuse and periodic cleanup.

```sh
sudo python3 -B app/master/tests/resource_recovery.py app/master/daemon/acl_master
```

### Alerts and notifications

Use an isolated VM. Real OOM occurs. A temporary Unix stream socket receives notifications. Tests check two levels of CPU, memory and task breaches, deduplication, recovery, OOM deltas, recipients, worker restarts, ordinary SIGKILL and disabling alerts live.

```sh
sudo python3 -B app/master/tests/resource_alerts.py app/master/daemon/acl_master
```

### Receiver and event queries

An isolated Linux VM runs master_monitor and two independent local receivers to test alert and death routing, CLI and API access, history restoration and log rotation. A limited service experiences real OOM. On Linux aarch64 without SETJMP/LONGJMP in the default lib_fiber build, build the C library with `make -B -C lib_fiber/c static JMP_CTX=USE_JMP_SYS`.

```sh
sudo python3 -B app/master/tests/resource_events.py app/master/daemon/acl_master app/master/tools/master_ctl/master_ctl app/master/tools/master_monitor/master_monitor
```

### Retention and Prometheus

Isolated VM only. Two real OOM events test count, expiry, rotation, reload, background cleanup and metrics. The last two arguments enable promtool validation and a temporary local Prometheus for scrapes and PromQL.

```sh
sudo python3 -B app/master/tests/resource_metrics.py app/master/daemon/acl_master /usr/bin/prometheus /usr/bin/promtool
```

### Real OOM stress tests

Run only in an isolated Linux VM with memory.events.local. Temporary services trigger kernel OOM by allocating and touching up to 80 MiB per round. Each scenario runs twice, using the replacement process in round two.

```sh
sudo python3 -B app/master/tests/resource_oom.py app/master/daemon/acl_master
```

| Scenario | Limits and load | Expected observations |
|---|---|---|
| service | Service 32 MiB, group 128 MiB | Service OOM while peers respond |
| group | Group 64 MiB, stress service uses more | Group OOM kills stress worker |
| whole-group | Group 64 MiB, resource_memory_oom_group = yes | Workers of both services die and restart |
| heavy-peer | Group 64 MiB, peer holds 36 MiB before stress allocates 26 MiB | Observe selection of the larger peer |
| protected-peer | Same as heavy-peer with stress +500 and peer −500 | Check selection shifts to stress worker and reread both scores after restart |

Each round queries management, probes a control Unix socket and checks replacement PID, membership and memory.max. In memory.events.local use oom for the triggering level and oom_kill for the victim service. Some kernels double-count the first PID on group kills. Compare logs and PID changes.

Kernel version, consumption and scores influence victim choice. Even without group kills the allocating process may survive. Isolate critical services in separate groups with individual hard caps.


### Linux worker integration tests

Run from app/master only in an isolated cgroup v2 VM. Tests trigger real OOM and force termination of the test instance.

```sh
sudo python3 -B tests/resource_workers.py daemon/acl_master tools/master_ctl/master_ctl tools/master_monitor/master_monitor /usr/bin/promtool /usr/bin/prometheus
```

Coverage includes two workers competing for CPU, hierarchical OOM, respawn, alerts and recovery, forwarding, history, reload, orphan cleanup after a crash and PromQL.

## Live base configuration

Linux cgroup v2 nodes advertise live_config=1 in resource_list. Use the local Unix socket. Match full paths exactly, retaining ../ segments. Supply existing group names.

```sh
sock=/opt/acl/var/public/master.sock
svc=/opt/acl/conf/service/demo.cf
master_ctl -s "$sock" resource_config_check "$svc" cpu_percent=75 memory_max=256M worker_cpu_percent=30 resource_group=tools
master_ctl -s "$sock" resource_config_apply "$svc" cpu_percent=75 memory_max=256M worker_cpu_percent=30 resource_group=tools
master_ctl -s "$sock" resource_config_apply tools cpu_percent=100
master_ctl -s "$sock" resource_config_apply "$svc"
master_ctl -s "$sock" resource_audit tx:TRANSACTION_ID
```

Omit master_ on service fields if desired. Use - to remove fields or omit all edits to apply saved settings. Pass revision to reject stale writes. Supported changes cover CPU, memory, swap, tasks, usage alerts, OOM monitoring and membership. Use normal releases for startup options, affinity and OOM scores. Removing the last worker default preserves existing isolated cgroups and PID policies.

Preflight stages and parses candidates without replacing files or moving processes. Execution rechecks processes and limits and rejects unsafe memory, swap or task reductions. Allocations can race the check. Moves leave historical memory charges in place. Priority remains timed, temporary, permanent, base.

Atomic replacement commits each service file. Failure attempts to restore limits and membership. Check actual cgroups and audit after incomplete rollback. Restart reconstructs state from committed files and persistent policies. Audit 102 indicates registration only. After timeout or missing results check files and runtime state. Web history is separate.

Run from app/master on an isolated test host to simulate file replacement failure.

```sh
sudo unshare -m --propagation private env ACL_TEST_PRIVATE_MOUNT=1 python3 -B tests/resource_config.py daemon/acl_master tools/master_ctl/master_ctl tools/master_web/master_web
```

## Live group management and service migration

Linux cgroup v2 uses resource_group_directory and the local Unix management socket.
Group and service directories and related files should belong to the daemon account without group or other write permissions.
Use real absolute directories. Initially start the upgraded daemon. Subsequent live operations require no reload or service restart.

```sh
sock=/opt/acl/var/public/master.sock
conf=/opt/acl/conf/service/imap.cf
master_ctl -s "$sock" resource_group_create mail cpu_percent=200
master_ctl -s "$sock" resource_group_create read parent=mail memory_max=256M
master_ctl -s "$sock" resource_migrate_check "$conf" group=read
master_ctl -s "$sock" resource_service_move "$conf" group=read
master_ctl -s "$sock" resource_group_update read memory_max=320M alert_memory_percent=85
master_ctl -s "$sock" resource_stat "$conf"
master_ctl -s "$sock" resource_service_move "$conf" group=-
master_ctl -s "$sock" resource_group_delete read
master_ctl -s "$sock" resource_group_delete mail
```

- Group and membership changes retain existing file formats. Empty groups acquire kernel directories on demand. Use resource_group_move to change parents.
  Before deletion remove service references, child groups and overrides. Existing resource_set and resource_reset
  manage temporary, permanent and timed overrides above file defaults.
- Preflight creates temporary candidate cgroups, validates controllers and limits and conservatively estimates additional threads and resident memory.
  It removes candidates afterward. Execution checks again. Identify services by full configuration path.
  Arbitrary PIDs are disallowed. Wait for stable workers and handle untracked descendants first.
- Workers move sequentially. PIDs may switch at different times. Linux retains existing
  memory charges after migration. Shared memory can inflate RSS estimates.
  Monitoring resamples under the destination. Running services removed from groups retain dedicated service directories.
- Configuration is staged in the same directory and atomically replaced after migration and verification. Failure attempts to reverse completed moves.
  After incomplete rollback compare each /proc/PID/cgroup with disk configuration.
  Crash recovery uses the last committed configuration. resource_orphan_policy governs survivors.
  Default refuse prevents duplicate startup with survivors. Status 102 indicates processing began. If only
  102 appears or the connection drops, verify disk and runtime state before retrying.

Run these tests in isolated Linux.

```sh
sudo python3 -B app/master/tests/resource_online.py app/master/daemon/acl_master app/master/tools/master_ctl/master_ctl
```
Reuse the Linux Makefile outputs to check rollback after commit failure. A separately linked temporary program
forces ENOSPC only on final rename of the test service configuration. Normal binaries remain unchanged.

```sh
sudo python3 -B app/master/tests/resource_online_rollback.py app/master/daemon "$PWD"
```

## Subtree and batch migration

```sh
master_ctl -s "$sock" resource_group_move read parent=storage check=1
master_ctl -s "$sock" resource_group_move read parent=storage
master_ctl -s "$sock" resource_group_move read parent=-
master_ctl -s "$sock" resource_service_batch read /opt/acl/conf/a.cf /opt/acl/conf/b.cf check=1
master_ctl -s "$sock" resource_service_batch read /opt/acl/conf/a.cf /opt/acl/conf/b.cf
master_ctl -s "$sock" resource_audit tx:1798427456-1492546-4
```

Choose an existing parent outside the moving subtree. All descendants must remain within 16 levels.
Subtree moves change only resource_parent in the subtree root file. Running services and workers keep overrides.
Batch moves update only master_resource_group of selected services. A batch allows 32 services,
a subtree 256. The affected path and membership summary is limited to 8192 bytes.
The daemon handles requests synchronously and moves one PID at a time. Check aggregate limits with check=1 off peak.
Preflight and execution are independent. Execution reassesses resources. Existing cgroup v2 memory accounting still applies.

Before commit the daemon persists .resource-move in the main configuration directory and temporary copies alongside each file.
The daemon account must own the main directory and files without group or other write permissions. Failed commits attempt to restore files and processes.
After a crash the orphan policy runs first. Before loading services the daemon checks the journal and reverses uncommitted changes.
If external replacements prevent file identification, recovery stops. Preserve the journal and related .acl-online- files for inspection.
Audit and configuration persist independently. Verify resource_stat and files if final audit is missing after commit.

```sh
sudo python3 -B app/master/tests/resource_batch.py app/master/daemon/acl_master app/master/tools/master_ctl/master_ctl
```
