# master_ctl command-line guide

[简体中文](master_ctl.md) | **English**

`master_ctl` connects directly to the `acl_master` management endpoint. Inspect running services, control individual services, change limits, migrate groups and query alerts and audit records without starting `master_web`.

## 1. First connection

Start with three read-only commands for the default installation.

```sh
/opt/soft/acl-master/bin/master_ctl -h
sudo /opt/soft/acl-master/bin/master_ctl -a list
sudo /opt/soft/acl-master/bin/master_ctl -a master_config
```

The first checks the local client. The others retrieve the service list and running configuration. On hosts with multiple instances, check `conf/main.cf` for `manage_addr` and specify `-s` explicitly. Verify `config_directory`, `queue_directory` and the service list before proceeding.

Run this setup once in the same shell as the examples. Omit `sudo` if you already have socket access.

```sh
base=/opt/soft/acl-master
ctl="$base/bin/master_ctl"
sock="$base/var/public/master.sock"

acl_master_command() {
    sudo "$ctl" -s "$sock" "$@"
}

acl_master_command -V -a list
acl_master_command -a stat -f "$base/conf/service/master_web.cf"
```

**The full `conf` path uniquely identifies a service.** `path` points to its executable. Services running the same program have separate configuration paths. Copy `/opt/soft/sgate/bin/../conf/sgate-client.cf` exactly as listed, including `..`. Paths refer to the daemon host.

Replace these two sample services with your test paths. Choose changes individually. Running every example as one script can disrupt services.

```sh
svc="$base/conf/service/imap.cf"
other="$base/conf/service/search.cf"
acl_master_command -a stat -f "$svc"
acl_master_command -a stat -f "$other"
```

### Choosing a management channel

- The default Unix socket is `/opt/soft/acl-master/var/public/master.sock`. Adjust `-s` for other installations.
- If `manage_addr` is `127.0.0.1:8190`, run `"$ctl" -s 127.0.0.1:8190 -a list`. This port is an example. Use the management address configured on the daemon.
- The client sends JSON over HTTP directly, bypassing Web login, approval and UI safeguards. Restrict socket and port access. For remote operations, log into the target host and use its local socket.
- Live configuration and migration require a local Linux Unix socket and root or the daemon’s effective UID. Resource controls require cgroup v2 and the relevant controllers. macOS supports ordinary service administration but cannot verify Linux limits.

## 2. Syntax and options

```text
master_ctl [options] -a ACTION [-f FULL_CONFIG_PATH]
master_ctl [options] RESOURCE_COMMAND [TARGET] [arguments...]
master_ctl [options] -a RESOURCE_COMMAND [-f FULL_CONFIG_PATH | -g GROUP] [arguments...]
master_ctl [-s ADDRESS] [-f FULL_CONFIG_PATH]
```

The last form starts interactive mode. Use `-a list` for a one-shot ordinary command. Writing `master_ctl list` or misspelling an action after `-a` may start interactive mode. For portability put short options before positional arguments.

| Option | Scope |
| --- | --- |
| `-h` | Show local usage. Use `help` interactively for more actions. |
| `-v` | Print the built-in client version and exit. Verify package version and server capabilities separately. |
| `-V` | Expand `list` details. Case matters. |
| `-s ADDRESS` | Select a Unix socket or `host:port`. |
| `-a ACTION` | Run one action. Resource commands also accept positional syntax. |
| `-f PATH` | Select a service by absolute configuration path or preset the interactive target. |
| `-g GROUP` | Select a resource group. Mutually exclusive with `-f`. |
| `-t MS` | Wait for worker feedback on `start` and `reload`. Default 0 skips waiting. |
| `-e SUFFIX` | Executable suffix for this `start` or `restart`, including any dot. |
| `-n NAME` | Use with `signal`, e.g. `-n SIGUSR1`. |
| `-j` | Print full JSON for noninteractive resource commands, including polling. |
| `-w SECONDS` | Wait 1–86400 seconds after each resource query. Stop with Ctrl+C. Writes and preflight checks cannot be polled. |

## 3. Services and daemon configuration

```sh
acl_master_command -a list
acl_master_command -V -a list
acl_master_command -a stat -f "$svc"
acl_master_command -a master_config
```

| Command | Reading the results |
| --- | --- |
| `list` | Status, name, type, process count, user and configuration path. On-demand services may listen with zero workers. |
| `-V -a list` | Inspect all processes. Verify paths and PIDs before batch operations. |
| `stat` | Detailed output for one path. If empty, check the path and instance with `list`. |
| `master_config` | Inspect the running configuration, especially `service_directory`, `file_exts`, `resource_group_directory`, `manage_addr` and `log_file`. |

`proc_max` is the process ceiling, `proc_prefork` the prefork count, `proc_total` the current count and `proc_avail` the available count. `listen_fd_count` counts listening descriptors. Compare PIDs and start times before and after migration to detect worker replacement.

## 4. Service lifecycle

Each command targets one configuration path. Stops, restarts and signals may interrupt requests. Avoid targeting the management service you are using.

### Start and restart

```sh
# Start an unloaded service and wait up to five seconds for feedback
acl_master_command -a start -f "$svc" -t 5000
acl_master_command -a stat -f "$svc"
```

`start` requires a readable configuration and existing executable. Duplicate paths are rejected. `restart` rereads configuration and restarts the service, attempting a start if unloaded.

```sh
acl_master_command -a restart -f "$svc"
acl_master_command -a stat -f "$svc"
```

If `/opt/demo/bin/imap` has a sibling `imap.new` ready for deployment, select it by suffix. `-e` appends directly to the executable path, replacing the default suffix for this invocation. The configuration filename and saved startup settings stay unchanged.

```sh
acl_master_command -a restart -f "$svc" -e .new
acl_master_command -a stat -f "$svc"
```

### Reload and signal

```sh
acl_master_command -a reload -f "$svc" -t 3000
```

`reload` sends SIGHUP to the service’s children. Application support determines whether workers reread settings and acknowledge completion. The daemon does not rescan service directories. See section 7 for live resource updates.

`proc_count` counts targets, `proc_signaled` counts signals sent and `proc_ok` counts successful acknowledgments. Without waiting, `proc_ok=0` alone cannot establish failure. `-t` controls server-side waiting. Client connection and I/O timeouts are separate. Check status and logs before retrying.

`signal` accepts the names `SIGINT`, `SIGHUP`, `SIGUSR1` and `SIGUSR2`. Check application handlers first. A process without a handler may exit.

```sh
acl_master_command -a signal -f "$svc" -n SIGUSR1
```

### Stop and force termination

```sh
# Normal stop
acl_master_command -a stop -f "$svc"
acl_master_command -a list
```

`stop` removes the service from the active list and closes listening and management channels. Existing children finish exiting. Services of type `none` are forcibly terminated. Old processes may outlast the listing.

`kill` directly terminates all children of a service still listed under the selected path. Run separately only when interruption is acceptable.

```sh
acl_master_command -a kill -f "$svc"
```

Both leave files in place. A subsequent daemon startup or scan can reload configurations in scope. Restore manually with `start`.

## 5. Resource queries and polling

Start with the inventory. The examples assume groups `mail` and `read`. Replace `1234` with an isolated worker PID from `resource_list`. See section 8 to create groups.

```sh
acl_master_command resource_list
acl_master_command resource_stat read
acl_master_command resource_stat "$svc"
acl_master_command resource_stat pid:1234

# Equivalent group and service queries using options
acl_master_command -a resource_stat -g read
acl_master_command -a resource_stat -f "$svc"
```

- `resource_list` takes no target and lists groups, services and isolated workers. `resource_stat` prints a summary and individual fields for a selected target.
- Use group name `read`. The hierarchical path `mail/read` is for display. A leading `/` selects a service path. Follow `pid:` with a positive integer. Specify the target only once.
- Workers sharing the service cgroup have no individual rows. Configure defaults such as `worker_cpu_percent` for per-worker monitoring.
- Check daemon capabilities with `acl_master_command -j resource_list`. Look for `live_config`, `online_groups` and `batch_moves`.

### Reading the resource table

| Column | Meaning |
| --- | --- |
| `KIND`, `STATE` | Target type and state. `active` indicates a binding, `unmanaged` no management. For `inactive` or `unavailable` inspect process counts, binding paths and logs. |
| `SERVICES`, `PROCS` | Service and process counts. `direct_services` counts immediate members only. |
| `CPU%/LIMIT%` | Sample and local ceiling. 100% equals one logical CPU. `90/150` uses 60% of the local allowance. |
| `MEM MiB/LIMIT` | Kernel memory charge and hard limit, in MiB for text and bytes for JSON. |
| `TASKS/LIMIT` | Current tasks and ceiling. Threads count too. |
| `KILLS` | Cumulative cgroup OOM kills. Compare samples or check event history for increases. |
| `GROUP / SERVICE CONFIG` | Group path, service configuration and PID where applicable. |

`max` indicates no local hard cap. Ancestors still apply. `-` means unavailable. Allow two samples after startup or migration. Parent usage includes descendants, so avoid double counting.

```sh
# Wait two seconds after each query. Stop with Ctrl+C
acl_master_command -w 2 resource_stat "$svc"

# Stream one JSON response per iteration
acl_master_command -j -w 5 resource_list
```

## 6. Temporary, timed and permanent overrides

Choose where to store a change.

| Goal | Command | Effect |
| --- | --- | --- |
| Cover a traffic spike | `resource_set` | Update one override layer without changing the base file. |
| Undo a layer | `resource_reset` | Remove the layer and recompute effective limits. |
| Change service or worker defaults or alert thresholds | `resource_config_check`, `resource_config_apply` | Validate, save and apply base settings live. |
| Reassign a service or subtree | Section 8 | Update saved membership and the live hierarchy. |

### Inspect and change policies

These scenarios are independent. Record `resource_overrides` first. Removing an overwritten layer cannot recover its previous values.

```sh
acl_master_command resource_overrides
acl_master_command resource_overrides "$svc"
acl_master_command resource_stat "$svc"

# Temporarily cap the whole service at 1.5 logical CPUs
acl_master_command resource_set "$svc" mode=temporary \
    cpu_percent=150 'reason=peak traffic'
acl_master_command resource_stat "$svc"
acl_master_command resource_reset "$svc" mode=temporary reason=finished
```

```sh
# Adjust for 30 minutes
acl_master_command resource_set "$svc" mode=timed ttl=1800 \
    cpu_percent=180 memory_max=768M reason=promotion
acl_master_command resource_overrides "$svc"

# Cancel early if required
acl_master_command resource_reset "$svc" mode=timed reason=ended
```

```sh
# Save a permanent group policy, inspect it and optionally remove it
acl_master_command resource_set read mode=permanent cpu_percent=220
acl_master_command resource_overrides read
acl_master_command resource_reset read mode=permanent

# Adjust one isolated worker
acl_master_command resource_set pid:1234 mode=timed ttl=600 cpu_percent=60
acl_master_command resource_stat pid:1234
acl_master_command resource_reset pid:1234 mode=timed
```

Fields merge independently in descending priority **timed → temporary → permanent → base**. A timed CPU change preserves a permanent memory cap. Group, service and worker constraints apply simultaneously.

| Mode | Lifetime and restrictions |
| --- | --- |
| `temporary` | Default for `resource_set` without mode or expiry. Lost on daemon restart. |
| `timed` | `ttl` ranges from 1 to 31536000 seconds. Specifying only `ttl` selects this mode. Each target has one timed layer, so changing expiry affects all its fields. Group and service deadlines persist and include downtime. |
| `permanent` | Groups and services only. Saved in policy state and restored on restart. |
| `all` | Reset only. **Omitting mode from `resource_reset` clears every override, including permanent ones.** |

`reason` accepts up to 256 bytes. Quote the entire `key=value` if it contains spaces. Use each key once. PID policies expire when the process exits. Replacements inherit worker defaults. The daemon may defer and retry restoration below current usage. Inspect `resource_overrides` for `pending_restore` and check usage.

### Common limit fields

| Field | Units and purpose |
| --- | --- |
| `cpu_percent` | Positive CPU percentage with up to two decimals. May exceed 100. |
| `cpu_period_us`, `cpu_burst_us` | Period and burst in microseconds. Period range 1000–1000000. Both require a local CPU limit. Burst requires kernel support. |
| `cpu_weight` | Relative weight under contention, 1–10000. No ceiling by itself. |
| `memory_high`, `memory_max` | Reclaim and throttling threshold followed by hard limit. The former cannot exceed the latter. |
| `memory_swap_max` | Swap ceiling. Zero disables swap. |
| `memory_low`, `memory_min` | Reclaim protection subject to ancestor settings. |
| `memory_oom_group` | `yes` can cause OOM to terminate multiple processes in the subtree together. |
| `tasks_max` | Combined processes and threads. `master_maxproc` separately controls service pool size. |

Use bytes or binary units such as `512M` and `2G`. Zero is not a universal reset. Before reducing memory or tasks, allow headroom to avoid reclaim pressure, OOM or thread creation failures.

## 7. Apply base configuration live

Assume an existing `read` group and default `service` scope. Preflight a 140% service cap, 90% per worker, memory limits and alerts.

```sh
acl_master_command resource_config_check "$svc" \
    resource_group=read cpu_percent=140 memory_max=640M \
    worker_cpu_percent=90 worker_memory_max=384M \
    alert_memory_percent=85 alert_oom=yes
```

Preflight parses the candidate, checks processes and capacity and may create temporary directories. Files and processes remain in place. After success, verify the target and submit identical parameters.

```sh
acl_master_command resource_config_apply "$svc" \
    resource_group=read cpu_percent=140 memory_max=640M \
    worker_cpu_percent=90 worker_memory_max=384M \
    alert_memory_percent=85 alert_oom=yes
acl_master_command -a stat -f "$svc"
acl_master_command resource_stat "$svc"
acl_master_command resource_overrides "$svc"
acl_master_command resource_audit "$svc"
```

- The service prefix `master_` is optional. Keep `worker_` for current and future worker defaults. The aggregate cap still applies.
- Supported updates require neither daemon reload nor worker restart. Handle application settings, CPU affinity and `oom_score_adj` separately. Overrides retain precedence.
- After editing resource fields on disk, run `acl_master_command resource_config_check "$svc"` followed by `acl_master_command resource_config_apply "$svc"` without changes. Save a copy first. The CLI does not create Web configuration backups.
- Remove a service field with `-`, e.g. `worker_cpu_percent=-`. Address dependent thresholds or periods in the same change. Existing worker directories may remain after the last limit is removed.
- Preflight and submission are independent. Supply `revision=VALUE` for concurrency checks if known. Reread on conflict. After incomplete rollback check files, active limits and membership.

You can also validate and apply base limits by existing group name.

```sh
acl_master_command resource_config_check read cpu_percent=240 memory_max=2G
acl_master_command resource_config_apply read cpu_percent=240 memory_max=2G
acl_master_command resource_stat read
```

## 8. Live group migration walkthrough

Record membership, limits and PIDs for two loaded test services. Assume both are ungrouped and `mail`, `read` and `archive` are unused. Reuse and preserve any existing groups.

### Create a hierarchy and change limits

In `main.cf` configure `resource_group_directory`, e.g. `/opt/soft/acl-master/conf/resource`. Keep group and service scan directories separate. The daemon account should own files and directories, with no group or other write access. Parents must exist. Names are unique per instance. Trees allow 16 levels and no cycles.

```sh
acl_master_command resource_group_create mail cpu_percent=400 memory_max=4G
acl_master_command resource_group_create read parent=mail \
    cpu_percent=200 memory_max=2G
acl_master_command resource_group_create archive cpu_percent=300 memory_max=3G
acl_master_command resource_group_update read cpu_percent=240
acl_master_command resource_list
```

Use `resource_group_update` for settings and `resource_group_move` to change parent. Empty groups may have no readings.

### Add one service

```sh
acl_master_command resource_migrate_check "$svc" group=read
acl_master_command resource_service_move "$svc" group=read
acl_master_command resource_stat "$svc"
acl_master_command -a stat -f "$svc"
```

Run the second command only after the first check succeeds. Expect `mail/read`. Replace the value after `group=` to change destination. `group=-` removes membership while preserving service limits.

### Move a subtree

Move `read` and descendants from `mail` to `archive`. Remove `check=1` after successful preflight to execute.

```sh
acl_master_command resource_group_move read parent=archive check=1
acl_master_command resource_group_move read parent=archive
acl_master_command resource_stat read
acl_master_command resource_stat "$svc"
acl_master_command -a stat -f "$svc"
```

Expect `archive/read`. The service remains in `read` under the new ancestor `archive`. Use `parent=-` to move to the root. Restore the parent before the next exercise.

```sh
acl_master_command resource_group_move read parent=mail check=1
acl_master_command resource_group_move read parent=mail
```

### Move several services

Give the destination followed by separate path arguments. Both services become direct members of `archive` while `read` remains under `mail`.

```sh
acl_master_command resource_service_batch archive "$svc" "$other" check=1
acl_master_command resource_service_batch archive "$svc" "$other"
acl_master_command resource_list
acl_master_command -a stat -f "$svc"
acl_master_command -a stat -f "$other"
```

Batches allow 32 services and subtree moves 256. Preflight reserves nothing. Execution rechecks resources and migrates PIDs sequentially, so switch times can differ.

### Verify the move

1. Compare `stat` PIDs and start times to confirm workers stayed running.
2. Use `resource_stat` to check `group_path` and `cgroup`. On Linux run `cat /proc/1234/cgroup` with the actual PID.
3. Compare CPU and fresh allocations on both sides. Old memory charges may remain until freed. Verify process paths if the old group still reports usage.
4. Save `transaction` and confirm the final audit result as described in section 9.

### Restore membership and delete empty groups

Use this cleanup only if both services started ungrouped. Otherwise return each to its original group. Check for services, children, references and policies. Delete only groups created here, from leaves to root.

```sh
acl_master_command resource_service_batch - "$svc" "$other" check=1
acl_master_command resource_service_batch - "$svc" "$other"
acl_master_command resource_list
acl_master_command resource_group_delete read
acl_master_command resource_group_delete mail
acl_master_command resource_group_delete archive
acl_master_command resource_list
```

## 9. Alerts, history and audit

| Command | Question |
| --- | --- |
| `resource_alerts` | Which thresholds remain breached? |
| `resource_history` | When did breaches, recoveries or OOM occur? |
| `resource_overrides` | Which overrides remain? Is restoration pending? |
| `resource_audit` | Which operation changed limits or membership and how did it end? |

All four query every record by default. Filter by group, service path or `pid:NUMBER`. Narrow a group investigation by querying individual paths.

```sh
acl_master_command resource_alerts
acl_master_command resource_history "$svc"
acl_master_command -j -a resource_history -f "$svc"
acl_master_command resource_overrides "$svc"
acl_master_command resource_audit "$svc"
acl_master_command resource_audit tx:config-1700000000-1234-1
```

Replace the value after `tx:` with the actual transaction ID. `102 prepared` indicates registration only. Check final status before retrying a timeout. Subtree and batch recovery journals reside in `config_directory/.resource-move`. Preserve them on recovery conflicts and inspect daemon logs.

### Investigating memory issues

- `alert_cpu_percent`, `alert_memory_percent` and `alert_tasks_percent` use percentages of local limits, 1–100 or 0 to disable. An 80% threshold on a 200% CPU cap trips at 160%.
- Two consecutive samples at or above threshold record `high`. Two below record `recovered`. History retains recoveries even when `resource_alerts` is empty.
- With `alert_oom` enabled, `oom` appears in history. `OOM/KILL` reports OOM and kill deltas. `local=` reports the local OOM delta. Compare ancestors and services to identify the source. PID changes alone do not prove OOM.
- History has count and age limits. Under `queue_directory` the daemon saves `resource-alerts.jsonl` and related files. `resource-policy.state` stores persistent policies and recent resource audits. `resource_audit` covers resources. Check daemon logs for ordinary service operations.

## 10. Interactive mode

Omit the action to open a prompt.

```sh
sudo "$ctl" -s "$sock" -f "$svc"
```

Enter these lines separately with actual paths. The parser splits on whitespace without shell expansion. Prefer one-shot commands for arguments with spaces.

```text
help
server
list
set /opt/soft/acl-master/conf/service/imap.cf 5000
stat
resource_list
resource_stat
resource_history /opt/soft/acl-master/conf/service/imap.cf
verbose
l
quit
```

| Command | Shortcut | Behavior |
| --- | --- | --- |
| `help`, `clear` | `h`, `c` | Show help or clear output. Clearing depends on readline support. |
| `server` | None | Show address. `server 127.0.0.1:8190` switches targets. An invalid or missing port appends `:8290`. For Unix sockets exit and restart with `-s`. |
| `set PATH [MS]` | None | Set the session path and optional wait time. |
| `timeout 3000` | `t` | Set the wait for subsequent starts and reloads. |
| `verbose` | `v` | Toggle detailed lists. |
| `list`, `stat [PATH]` | `l`, `s` | Show all services or the current one. |
| `start`, `restart`, `stop`, `kill` | None | Supply a service path or use the current one. |
| `reload PATH 3000` | `r` | Reload and change the session timeout. `reload` alone uses current settings. |
| `signal PATH SIGUSR1` | `k` | **`k` sends a signal.** Type `kill` in full to terminate a service. |
| `master_config` | None | Show daemon configuration. |
| `resource_*` | None | Enter resource commands with positional arguments. Use noninteractive `-j` and `-w` for JSON and polling. |
| `quit`, `exit` | `q`, `e` | Exit the client. The daemon continues running. |

Explicit paths in ordinary service commands update the session default. `resource_stat` accepts that default. Alerts, history, policies and audit still query all when unspecified. Always specify a target for resource changes. Recheck the path after switching instances.

## 11. Scripting and troubleshooting

Ordinary commands may exit 0 even on failure. Check `status`, errors and subsequent `stat` or `list`. Interactive `ok` alone does not confirm the operation.

Resource commands require `status` 200 and an array in `data`. One-shot success exits 0 and failure exits nonzero. `-j` prints JSON before checking status. This example requires `jq` and checks exit status before extracting usage.

```sh
if result=$(acl_master_command -j resource_stat "$svc"); then
    printf '%s\n' "$result" | jq -e '
        .data[] | {conf, group_path, state, cpu_usage_percent,
                   cpu_limit_percent, memory_current, memory_max, oom_kill}'
else
    printf '%s\n' "Resource query failed. Check the address and target path." >&2
fi
```

| Symptom | Checks |
| --- | --- |
| `no valid response` or `request error` | Check `main.cf` for `manage_addr`, daemon availability and `ls -l "$sock"`. If only new commands fail, compare versions. |
| `filepath null` or missing details | Copy the `conf` field from `-a list` using `-f` for ordinary commands. |
| `expected unique key=value arguments` | Check duplicate keys, empty values, spaces around equals signs and quoting of reasons with spaces. |
| Queries work but changes fail | Verify the Unix socket, caller identity, directory ownership, file permissions, controllers and delegation. |
| Unexpected limits | Check base settings, `resource_overrides`, local and shared ancestor caps, then CPU throttling. |
| Missing worker | Check `stat` for PID changes and `resource_list` for isolated workers. |
| Need Prometheus text | `-j` returns management JSON. Enable `resource_prometheus = 1` and run `sudo curl -fsS --unix-socket "$sock" http://localhost/metrics`. |

See [resource management](resource_management_EN.md), [master_web](master_web_EN.md) and the [management protocol](protocol_EN.md). Client sources include [main.cpp](../tools/master_ctl/main.cpp) and [resource_query.cpp](../tools/master_ctl/resource_query.cpp).
