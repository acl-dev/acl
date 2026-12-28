# Managing child process resources in acl_master

[简体中文](resource_management.md) | **English**

This guide covers deployment and internals for administrators and developers using Linux cgroup v2 and `/opt/soft/acl-master`. Before applying sample limits, measure peak load, thread counts and memory consumption.

- Start with [environment checks](#environment-checks) and [Web configuration](#web-configuration).
- For deployment templates see [file examples](#configuration-file-examples).
- For live changes and automation see [CLI operations](#command-line-operations) and the [management API](#management-api).
- If saved and live limits disagree, see [verification and troubleshooting](#verification-and-troubleshooting).

## Design and hierarchy

The **full service configuration path** identifies a service. Separate configurations for one executable can have different limits and share a group ceiling. The identifier survives PID changes across restarts.

In this mail example `mail` covers the entire workload and `read` handles reads. The `imap.cf` and `search.cf` services already exist. The diagram abbreviates paths. Supply full paths in commands.

```text
cgroup subtree for one acl_master instance           CPU       Memory limit
└── mail                                            300%       2 GiB
    ├── read                                        200%       1 GiB
    │   ├── imap.cf                                 120%     512 MiB
    │   │   ├── Worker A                             80%     320 MiB
    │   │   └── Worker B                             80%     320 MiB
    │   └── search.cf                               100%     640 MiB
    └── smtp.cf                                     150%       1 GiB
```

**Each process is subject to its own limits and every ancestor’s limits.** Shared ceilings neither reserve resources nor divide them equally.

- `100%` equals one logical CPU. Each busy IMAP worker may use 80%, both together 120%. If A averages 80%, B has roughly 40% left in that period.
- The two workers have individual limits totaling 640 MiB but share 512 MiB. If IMAP uses 500 MiB, `read` has about 524 MiB remaining within 1 GiB.
- `read` and `smtp.cf` have CPU caps totaling 350%, yet `mail` caps the aggregate at 300%. Parent statistics include descendants. Avoid double counting.

A service may have one direct group or use only service or worker limits. Groups have at most one parent and 16 levels. Existing services without limits continue to run.

## From configuration to kernel

| Stage | Daemon behavior |
| --- | --- |
| Load | Read main, group and service files. Resolve parents and validate names, cycles, limits and thresholds. |
| Prepare | Derive identifiers from instance configuration directory and service paths. Create cgroups as needed, enable controllers and merge policies. |
| Spawn | Prepare the worker directory. The child joins its cgroup before dropping privileges and executing. Failure to apply required limits prevents startup. |
| Run and sample | The kernel enforces limits. acl_master samples usage and event counters for queries, alerts and Prometheus. |
| Exit and replace | Release bindings and try to remove empty directories. Replacement workers follow existing process management rules, rejoin the hierarchy and receive current limits. |

The daemon stays outside the workload subtree. Groups aggregate separate service directories. Workers share a service directory by default. Per-worker limits or worker OOM monitoring create a directory per worker, shared with its threads and descendants that inherit membership.

```text
<resource_cgroup_root>/acl-master-<instance-id>/
└── group-mail/
    ├── group-read/
    │   ├── service-<imap-config-id>/
    │   │   ├── worker-<id>/
    │   │   └── worker-<id>/
    │   └── service-<search-config-id>/
    └── service-<smtp-config-id>/
```

Avoid constructing paths from PIDs. Read Resource Details, the `resource_stat` response’s `cgroup` field or `/proc/<PID>/cgroup`.

## Environment checks

### 1. Check instance and controllers

Run these read-only commands on Linux. Verify the installation and socket belong to the intended instance. Substitute a custom `resource_cgroup_root` if configured.

```sh
base=/opt/soft/acl-master
sock="$base/var/public/master.sock"
ctl="$base/bin/master_ctl"
root=/sys/fs/cgroup

stat -fc %T "$root"
cat "$root/cgroup.controllers"
cat "$root/cgroup.subtree_control"
sudo "$ctl" -s "$sock" resource_list
```

Expect `cgroup2fs`. CPU, memory and task limits require `cpu`, `memory` and `pids` respectively. Delegate controllers and grant the daemon rights to create subdirectories, write control files and move processes. Check parent delegation and mount permissions in containers or systemd. Leave other instances untouched.

### 2. Check main configuration

Edit matching entries in `/opt/soft/acl-master/conf/main.cf` in place. Only relevant fields are shown.

```ini
service_directory = /opt/soft/acl-master/conf/service
resource_group_directory = /opt/soft/acl-master/conf/resource
manage_addr = /opt/soft/acl-master/var/public/master.sock
resource_prometheus = 1

# Optional settings with defaults
#resource_cgroup_root = /sys/fs/cgroup
#resource_monitor_all = 0
#resource_history_limit = 256
#resource_history_ttl = 0
#resource_orphan_policy = refuse
#resource_orphan_timeout = 10
#resource_cleanup_interval = 60
```

- Fresh DEB, RPM and macOS installs enable metrics from 3.5.5-11 onward. Upgrades preserve main configuration. The source default is off. Linux cgroup limits work independently of metrics export.
- Separate group and service scan directories. Only top-level regular `.cf` and `.conf` files are scanned for groups. Symlinks are skipped. Configuration defines the hierarchy without nested folders.
- For Web group management check that `conf/master_web.access.deploy` contains `groups local /opt/soft/acl-master/conf/resource` matching main configuration. Substitute custom node names. Loaded services are discovered by configuration path.
- After manual changes to main or group files reload the instance with `sudo sh /opt/soft/acl-master/sh/master.sh reload` on standard installations. This reads other pending changes and can replace workers. Prefer live operations for supported limits and membership changes.

## Web configuration

1. Sign in to master_web and select the node. Verify configuration directory and management address in Main Configuration, then inspect services and baseline usage in Resource Monitor.
2. Open Resource Groups. Create root `mail` and child `read` with parent `mail`. Enter the illustrated limits. Empty groups may remain idle until first use.
3. Find IMAP in Services or Resource Monitor. Verify its path and open Resource Settings. Choose `read` and set aggregate and per-worker limits. Add search to `read` and SMTP to `mail`.
4. Supported local nodes default to saving and applying immediately. Review differences and preflight results. For save-only changes, apply pending settings later. Follow existing permission and approval rules for controlled releases.
5. Expand Resource Monitor and inspect configured, local runtime and effective hierarchical limits in Resource Details. For temporary changes adjust the quota and review layers and expiry in Quota Policies.

The Web, file and CLI examples are independent. Skip groups already created.

## Configuration file examples

### Define groups

Define the root in `conf/resource/mail.cf`.

```ini
resource_group = mail
resource_cpu_percent = 300
resource_memory_max = 2G
resource_alert_memory_percent = 85
resource_alert_oom = yes
resource_alert_notify_addr = /opt/soft/acl-master/var/public/monitor.sock
```

Define the child in `conf/resource/read.cf`.

```ini
resource_group = read
resource_parent = mail
resource_cpu_percent = 200
resource_memory_max = 1G
resource_tasks_max = 512
```

Names are unique per instance, case-sensitive and 1–128 characters long. Use ASCII letters, digits, underscores, hyphens and dots without a leading dot. Match filenames to names. Missing parents, duplicates, cycles and excessive depth fail validation.

### Assign services

Place the snippets **inside existing service blocks**. Retain commands, listeners, users and process counts. Resource settings do not automatically create two workers.

In `conf/service/imap.cf` cap both total and individual usage.

```ini
master_resource_group = read
master_cpu_percent = 120
master_memory_high = 448M
master_memory_max = 512M
master_tasks_max = 192
master_alert_memory_percent = 80
master_alert_oom = yes
master_alert_notify_addr = /opt/soft/acl-master/var/public/monitor.sock

master_worker_cpu_percent = 80
master_worker_memory_max = 320M
master_worker_tasks_max = 128
master_worker_alert_cpu_percent = 90
master_worker_alert_oom = yes
```

In `conf/service/search.cf` share the read group budget with IMAP.

```ini
master_resource_group = read
master_cpu_percent = 100
master_memory_max = 640M
```

In `conf/service/smtp.cf` join the root directly.

```ini
master_resource_group = mail
master_cpu_percent = 150
master_memory_max = 1G
```

Prepare files before first start. Reload group definitions after editing them directly on running instances. For saved live fields of loaded services use `resource_config_apply` below. Prefer the live API when first isolating running workers because normal reload follows a different path.

### Parameter reference

Prefixes choose scope. `resource_memory_max` limits the group, `master_memory_max` the service and `master_worker_memory_max` each worker.

| Suffix | Kernel file | Notes |
| --- | --- | --- |
| `cpu_percent` | `cpu.max` | Positive, up to two decimals. With the default 100000 µs period, 120% maps to `120000 100000`. |
| `cpu_period_us`, `cpu_burst_us` | `cpu.max`, `cpu.max.burst` | Period 1000–1000000 µs. Burst needs kernel support. Both require a local CPU cap. |
| `cpu_weight` | `cpu.weight` | Relative weight 1–10000 among peers. No cap by itself. |
| `memory_high` | `memory.high` | Reclaim and throttling threshold at or below the hard limit. |
| `memory_max` | `memory.max` | Hard cap. Insufficient reclaim may trigger OOM. |
| `memory_swap_max` | `memory.swap.max` | Separate swap cap. Zero disables swap. |
| `memory_low`, `memory_min` | `memory.low`, `memory.min` | Reclaim protection subject to ancestors. |
| `memory_oom_group` | `memory.oom.group` | Defaults to `no`. `yes` may terminate multiple processes in a subtree together. |
| `tasks_max` | `pids.max` | Combined process and thread limit. Use `master_maxproc` to manage worker count. |

Use integer bytes or binary suffixes `K`, `M` and `G`. Remove fields to clear them. Zero has field-specific semantics.

The default is `master_resource_scope = service`. Legacy `process` scope applies `master_` limits per worker, requires at least one and cannot mix with `master_worker_` limits. Use default scope and both field sets to constrain both levels.

Set `master_cpu_affinity = 0,2-4` to select CPUs available to the daemon. Affinity controls placement and `cpu_percent` controls CPU time. Affinity alone creates no dedicated cgroup.

## Command-line operations

Assume loaded services. Define the variables once. Copy paths containing `bin/../conf/` exactly as listed without normalization or substitution of process names or basenames.

```sh
base=/opt/soft/acl-master
sock="$base/var/public/master.sock"
imap="$base/conf/service/imap.cf"
search="$base/conf/service/search.cf"

master_resource_ctl() {
    sudo "$base/bin/master_ctl" -s "$sock" "$@"
}

master_resource_ctl resource_list
master_resource_ctl resource_stat read
master_resource_ctl -j resource_stat "$imap"
```

`resource_stat read` includes the group, descendants, services and isolated workers. A service path returns that service and isolated workers. Use `resource_stat pid:1234` with a real isolated PID.

### Save and apply base settings immediately

With `read` configured, assign IMAP and adjust total and worker defaults in one operation.

```sh
master_resource_ctl resource_config_check "$imap" \
    resource_group=read cpu_percent=140 memory_max=640M \
    worker_cpu_percent=90 worker_memory_max=384M
```

Check status before submission. Preflight parses the candidate and checks processes and capacity. It may create temporary directories without moving processes or replacing production files.

```sh
master_resource_ctl resource_config_apply "$imap" \
    resource_group=read cpu_percent=140 memory_max=640M \
    worker_cpu_percent=90 worker_memory_max=384M
master_resource_ctl resource_stat "$imap"
master_resource_ctl resource_audit "$imap"
```

- Omit `master_` if desired but keep `worker_`. Delete a field with `-`, e.g. `worker_cpu_percent=-`. Clear a dependent CPU alert threshold in the same request.
- After manual edits run `master_resource_ctl resource_config_apply "$imap"` to apply saved resource fields. This excludes application settings, CPU affinity and OOM scores.
- Live defaults affect current and future workers. Existing overrides persist. Worker directories may remain after removing the last default to preserve individual PID policies.
- Single-service changes stage configuration, recheck, apply kernel settings and atomically replace the file. Failure triggers attempted restoration of limits and membership. Check actual cgroups and files after incomplete rollback. The Web UI also keeps version backups.

### Temporary, timed and permanent changes

For short peaks use `resource_set` to override base values without editing service or group files. Assume a bound service without other overrides.

```sh
master_resource_ctl resource_set "$imap" cpu_percent=160 \
    mode=timed ttl=1800 reason=peak
master_resource_ctl resource_overrides "$imap"
master_resource_ctl resource_stat "$imap"
```

The service now has a 160% CPU cap subject to group and worker limits. After 30 minutes it returns to the current base unless another layer applies. End early with `master_resource_ctl resource_reset "$imap" mode=timed`.

| Priority, highest first | Targets | Lifetime |
| --- | --- | --- |
| `timed` | Groups, services, isolated workers | `ttl` in seconds. Group and service deadlines persist across downtime. |
| `temporary` | Groups, services, isolated workers | Default, current binding only. Lost on daemon restart. |
| `permanent` | Groups and services | Stored per instance and reapplied after reload or restart. |
| Base | Groups, services, worker defaults | Configuration files, updated live with `resource_config_apply`. |

Fields merge separately. A timed CPU setting preserves permanent memory limits. Each target has one timed layer with a shared deadline. PID policies expire on exit and never transfer to replacements.

```sh
# Check targets and existing policies before these independent examples.
master_resource_ctl resource_set read mode=permanent cpu_percent=220
master_resource_ctl resource_set pid:1234 mode=temporary cpu_percent=60
master_resource_ctl resource_reset pid:1234 mode=temporary
master_resource_ctl resource_reset read mode=permanent
```

**Specify reset mode explicitly.** `resource_reset` without `mode` clears all layers including permanent. If restoring a limit below usage, acl_master retains the current value and retries. Check `pending_restore`.

### Live group creation, migration and deletion

Start from `mail/read` above in a test environment. Confirm each step before proceeding. Membership persists without a daemon reload or worker restart under normal conditions.

```sh
# Create a sibling and update limits
master_resource_ctl resource_group_create archive parent=mail cpu_percent=150
master_resource_ctl resource_group_update archive cpu_percent=200

# Move one service after successful preflight
master_resource_ctl resource_migrate_check "$search" group=archive
master_resource_ctl resource_service_move "$search" group=archive
master_resource_ctl resource_stat archive

# Move the read subtree under archive and back to mail
master_resource_ctl resource_group_move read parent=archive check=1
master_resource_ctl resource_group_move read parent=archive
master_resource_ctl resource_stat mail
master_resource_ctl resource_group_move read parent=mail

# Move two services together and restore membership
master_resource_ctl resource_service_move "$search" group=read
master_resource_ctl resource_service_batch archive "$imap" "$search" check=1
master_resource_ctl resource_service_batch archive "$imap" "$search"
master_resource_ctl resource_service_batch read "$imap" "$search" check=1
master_resource_ctl resource_service_batch read "$imap" "$search"
master_resource_ctl resource_group_delete archive
```

- `parent=-` promotes a group to the root. `group=-` removes a service from its group while preserving service limits. Before deletion move direct members and children and resolve references and overrides.
- Batches allow 32 services and subtree moves 256. Preflight and execution are separate. PIDs move and undergo verification sequentially, so switch times can differ.
- Memory allocated before migration can remain charged to the old group until freed. Check new allocations and actual cgroup paths.
- Batch and subtree moves use `.resource-move` in the main configuration directory. Failed process or file commits trigger rollback attempts. Audit status 102 means registered only. Check `master_resource_ctl resource_audit "tx:TRANSACTION_ID"` before retrying after timeouts.

## Management API

Both clients use the acl_master API. This example accesses the Unix socket directly using `sock` from above. Match URL and JSON command names.

```sh
sudo curl --unix-socket "$sock" \
    -H 'Content-Type: application/json' \
    --data '{"cmd":"resource_stat","data":{"group":"read"}}' \
    'http://localhost/?cmd=resource_stat'
```

| Purpose | Commands | Target or parameters |
| --- | --- | --- |
| Tree and details | `resource_list`, `resource_stat` | Select one of `group`, `path` or `pid` as needed. |
| Check or commit base | `resource_config_check`, `resource_config_apply` | `path` or `group` alongside limits. Optional `revision` guards concurrent changes. |
| Set or reset policy | `resource_set`, `resource_reset` | Place settings in `limits` and supply `mode`, `ttl` and `reason` alongside `limits`. |
| Policies and operations | `resource_overrides`, `resource_audit` | Filter by target or audit transaction. |
| Events | `resource_alerts`, `resource_history` | Query active and historical events separately. |

Live configuration and migration require the local Unix socket and root or the daemon’s effective UID. The daemon account should own relevant directories and files without group or other write access. Keep management private. Web `POST /api` has its own node, token and role checks and request format. See the [protocol](protocol_EN.md) and [Web guide](../tools/master_web/README.md).

Live fields include CPU, memory, swap, tasks, three usage thresholds, OOM monitoring and membership. Use configuration releases for `master_resource_scope` or notification addresses. Leave headroom when lowering memory, swap or tasks because usage may grow after preflight.

## Monitoring, alerts and OOM

### Reading metrics

`cpu_usage_percent` uses 100% per logical CPU. An 80% threshold on a 200% quota trips at 160%. `cpu_throttled_percent` measures the fraction of throttled periods. Allow two samples after startup or migration.

`memory_current` is the kernel charge and can differ from summed RSS. `tasks_current` includes threads. `max` indicates no local hard cap. Ancestors still apply. Missing data is unknown.

### Alerts and notifications

Configure `alert_cpu_percent`, `alert_memory_percent`, `alert_tasks_percent` and `alert_oom` separately per group, service and isolated worker using the appropriate prefixes. Set 1–100 or 0 to disable. Percentages require matching local hard limits.

Samples run about once per second. Two consecutive readings at or above threshold record `high` and two below record `recovered`. OOM uses kernel counter deltas and appears only in history. SIGKILL alone cannot establish cause.

```sh
master_resource_ctl resource_alerts read
master_resource_ctl resource_history "$imap"
master_resource_ctl resource_audit "$imap"
```

Point `alert_notify_addr` at a recent master_monitor to distinguish resource alerts from process deaths. Without notifications use daemon logs and event queries. Workers inherit service resource notification destinations and recipients by default.

| Location | Purpose |
| --- | --- |
| `queue_directory/resource-alerts.jsonl` and `.1` | Alert and recovery history. Default 256 queryable records. `resource_history_ttl = 0` disables age expiry. Set a period such as `7d` if needed. |
| `queue_directory/resource-policy.state` | Permanent and timed group and service policies and recent resource audit. |
| `config_directory/.resource-move` | Recovery journal for subtree and batch moves. Preserve evidence on conflicts. |

### OOM scope and recovery

A worker reaching its own hard limit confines victim selection to that subtree. A shared group breach can affect several services. Consider `master_oom_score_adj = 500` for expendable workers and `master_oom_score_adj = -500` for critical ones. Range −1000 to 1000. Lowering scores may require privileges. Scores bias selection without guaranteeing order. Restart affected workers.

Avoid `resource_memory_oom_group = yes` on shared groups needing different protection levels. Use separate service limits and plan ancestor capacity. Group OOM can affect peers. System exhaustion can affect processes outside the subtree.

Inspect `memory.events.local` at the triggering level and `memory.events` at the victim. Verify recovery under prefork, demand and throttling rules. Replacements inherit current service and worker defaults. For repeated kills check startup peaks and shared headroom.

### Prometheus

The Web Prometheus page reads live metrics directly without a separate Prometheus installation. Use an external collector for history. Verify locally.

```sh
sudo curl -fsS --unix-socket "$sock" http://localhost/metrics \
    | grep '^acl_master_resource_info' | head
```

If empty, check `resource_prometheus = 1` on the selected instance and confirm loaded groups or services. `resource_monitor_all = 1` requests more available controllers independently of export. Restrict remote scrapes because labels may expose paths.

## Crash recovery

Surviving workers remain constrained after a daemon crash. Empty cgroups may persist after exit. On restart the daemon locks the instance, checks its leftover cgroups, recovers unfinished migrations and loads services.

| `resource_orphan_policy` | Handling surviving processes |
| --- | --- |
| `refuse` (default) | Preserve existing processes and block duplicate startup for the same path. |
| `terminate` | Send SIGTERM. Skip services with survivors after timeout. |
| `kill` | Attempt graceful termination, then SIGKILL processes still in scope after timeout. In-flight requests may be lost. |
| `ignore` | Allow new processes without adopting old ones. Duplicate work and port conflicts are possible. |

Defaults are `resource_orphan_timeout = 10` seconds and `resource_cleanup_interval = 60` seconds. Startup checks cover identifiable managed cgroups only. Keep configuration directory, cgroup root and service paths stable. Consider `master_parent_death_signal = TERM` for parent death handling alongside orphan checks.

## Verification and troubleshooting

Save `resource_stat` before and after live changes and compare PIDs in Service Details. Replace the PID to inspect one worker under the default cgroup v2 mount.

```sh
pid=1234
relative=$(awk -F: '$1 == "0" {print $3}' "/proc/$pid/cgroup")
if [ -n "$relative" ] && [ "$relative" != "/" ]; then
    dir="/sys/fs/cgroup$relative"
    printf '%s\n' "$dir"
    for file in cpu.max memory.current memory.max memory.events pids.max; do
        if [ -r "$dir/$file" ]; then
            printf '%s\n' "$file"
            cat "$dir/$file"
        fi
    done
fi
```

In the initial example worker `cpu.max` should read `80000 100000` and `memory.max` should read `335544320`. Its IMAP parent should show `120000 100000` and `536870912` respectively, assuming no overrides or subsequent changes.

| Symptom | Checks |
| --- | --- |
| Old limits after saving | Check save-only state, `resource_overrides` and ancestor limits. Look for pending changes, policy overrides and ancestor restrictions. |
| Missing service in group | Compare full path, saved `master_resource_group` and running `group_path`. Migrate live if only saved. |
| No worker row | Check worker quotas or OOM monitoring. A service-only cap normally shares one directory. |
| 403 or 409 | Check socket identity, Web permissions, revisions, directory modes, controllers, usage and process inventory. Resolve conflicts and rerun preflight. |
| Cannot lower memory or tasks | Check usage and overrides. Release resources first and leave room for growth. |
| Old group retains memory | Compare `/proc/<PID>/cgroup`, new allocations and release of old charges before concluding migration failed. |
| Service absent after restart | Inspect logs, old PIDs, `cgroup.events` and its `populated` field, and migration journals. Identify surviving processes before acting. |

## Source guide

| Module | Responsibility |
| --- | --- |
| [main.cpp](../daemon/main.cpp), [master_recovery.cpp](../daemon/master/master_recovery.cpp) | Instance lock, startup, orphan handling and cleanup. |
| [master_resource.cpp](../daemon/master/master_resource.cpp), [master_spawn.cpp](../daemon/master/master_spawn.cpp) | Limit parsing, hierarchy, cgroup preparation and entry, worker startup and release. |
| [master_config_live.inc](../daemon/master/master_config_live.inc), [master_policy.cpp](../daemon/master/master_policy.cpp) | Live base commits, policy merging, expiry and audit. |
| [master_group.inc](../daemon/master/master_group.inc), [master_migrate.inc](../daemon/master/master_migrate.inc), [master_batch.inc](../daemon/master/master_batch.inc) | Group files, migration checks, PID moves, commit and rollback. |
| [master_stats.cpp](../daemon/master/master_stats.cpp), [master_alerts.cpp](../daemon/master/master_alerts.cpp) | Sampling, thresholds, events and retention. |
| [resource_stat.cpp](../daemon/manage/action/resource_stat.cpp), [prometheus.cpp](../daemon/manage/action/prometheus.cpp) | API, target selection and export. |
| [resource_query.cpp](../tools/master_ctl/resource_query.cpp), [master_web](../tools/master_web/README.md) | CLI options, Web entry points and permissions. |

See the [resource limit reference](resource_limits_EN.md) for ranges, notification payloads and isolated testing. Run OOM stress, forced exits and fault injection only on dedicated test instances.
