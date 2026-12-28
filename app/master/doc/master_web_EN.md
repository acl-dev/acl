# master_web design, installation and operations guide

[简体中文](master_web.md) | **English**

master_web is the acl_master administration console. Manage services and resources, investigate alerts, edit configurations, approve releases and audit changes across multiple authorized instances.

Examples use the **acl-master 3.5.5-12** layout under `/opt/soft/acl-master`. The node is `local`, groups are `mail` and `read`, and `imap` is a sample service. Deploy your own workloads separately. Packages do not create these example services.

| Task | Start here |
| --- | --- |
| Install, sign in and verify connectivity | [Installation and first login](#installation-and-first-login) |
| Read manuals in the console | [Online help](#online-help) |
| Understand component interactions | [System design](#system-design) |
| Configure listeners, static files and management sockets | [Instance and file settings](#instance-and-file-settings) |
| Grant access or connect a second host | [Users and roles](#users-and-roles), [Remote configuration](#multiple-nodes-and-remote-configuration) |
| Inspect processes, limit resources and investigate alerts | [Workspace](#workspace), [Monitoring and audit](#monitoring-and-audit) |
| Edit, compare and restore files | [Main configuration and file management](#main-configuration-and-file-management) |
| Batch releases, approvals, automatic canaries and recovery | [Releases](#releases) |
| Automate operations or investigate errors | [API and source guide](#api-and-source-guide), [Troubleshooting](#troubleshooting) |

## System design

### Components and request flow

```text
Browser
  │  GET /, /app.js, /en.js, /help.js, /markdown-it.min.js, /style.css, /logo.svg
  │  POST /api + Bearer token
  ▼
master_web
  ├── Validate account, node, role, group scope and target
  ├── Local socket or registered endpoint ──► acl_master
  │                                         ├── Supervise services and workers
  │                                         ├── Manage Linux cgroup v2
  │                                         ├── Return statistics, alerts, audit and /metrics
  │                                         └── Notify master_monitor when configured
  ├── Local files ──► Configurations, backups, release transactions and Web audit
  └── Remote proxy ──► Remote master_web ──► Remote files and acl_master
```

- The **browser** renders pages, searches, shows diffs, submits operations and refreshes data. Local HTML, CSS, JavaScript and SVG files require no CDN. Requests go only to the signed-in console. The browser never accesses the kernel or management socket directly.
- **master_web** uses ACL’s `acl::master_fiber` and HTTP server. It selects nodes from trusted access files, validates targets and permissions and calls management APIs or performs restricted file operations. Releases, approvals, recovery and notifications have persistent records.
- **acl_master** supervises processes, resource hierarchies and runtime limits. Closing the browser leaves kernel enforcement, sampling and alerts running. Use master_ctl independently if the console is unavailable.
- **master_monitor** receives configured resource and process exit events. The Web alert list comes from acl_master and remains available without forwarding.

### Identifying objects

| Object | Identity and use |
| --- | --- |
| Node | Name in the access file, e.g. `local`. It maps to a registered management endpoint. Browsers cannot supply arbitrary addresses. |
| Service | Node and full configuration path. Two configurations of the same executable are independent. Preserve paths exactly, including `bin/../conf/`. |
| Worker | Live PID within a service. For historical queries also check time and path because PIDs can be reused. |
| Resource group | Unique name per instance. `mail/read` is a path and `read` the name. |
| Editable configuration | Node, configuration ID and mapped path. Main configuration uses `main`. Service IDs usually omit the extension. Conflicts and reserved names can yield different IDs. Check the UI. |
| Release target | Node, configuration ID, revision read and proposed content. Execution rechecks revisions to prevent lost updates. |

### Three ways to make changes

| Goal | Recommended action | Disk and runtime effects |
| --- | --- | --- |
| Change service defaults | Resource settings → Save & apply now | Updates files and running limits. Existing overrides retain priority. |
| Handle peaks or adjust a PID | Resource monitor → Adjust limits | Updates policy while preserving base files. |
| Change startup, listeners or application settings | Configuration or Releases | Saving updates files only. Releases run authorized restarts or custom programs and check results. |

For example, change a 100% CPU base to 120% while a temporary 150% override is active. Even after applying immediately the displayed limit may remain 150%. Removing that layer exposes 120% if no others apply. Ancestor caps still constrain usage.

## Installation and first login

### Install a package

Run one command for your OS and architecture from the package directory. Substitute actual filenames.

```sh
# Ubuntu / Debian
sudo dpkg -i ./acl-master_3.5.5-11_amd64.deb

# RPM-based Linux
sudo rpm -Uvh ./acl-master-3.5.5-11.x86_64.rpm

# macOS
sudo installer -pkg ./acl-master-3.5.5-11-macos.pkg -target /
```

Packages include acl_master, master_ctl, master_ctld, master_monitor and master_web. Fresh installs generate local access files and a random administrator token. Upgrades preserve configuration and credentials, so new template switches may be absent. Back up configuration, access files and release records and check whether installation scripts restart the instance.

**Check service state first.** Use the following commands on systemd-managed Linux installations. Skip startup if already running.

```sh
sudo systemctl status acl-master.service
# Run only when stopped
sudo systemctl start acl-master.service
```

Without systemd use the installation scripts. On multi-instance hosts verify the directory and PID file first.

```sh
base=/opt/soft/acl-master
sudo sh "$base/sh/master.sh" status
# Run only if this instance is stopped
sudo sh "$base/sh/master.sh" start
```

acl_master scans `conf/service/` at startup. Standard installations place `master_web.cf` there. Avoid duplicating it in `services.cf`.

### First login

1. On the server run `curl -fsS http://127.0.0.1:8088/health`. A response of `ok` confirms Web availability only. Node connectivity and permissions still need verification.
2. On a trusted terminal run `sudo less /opt/soft/acl-master/conf/master_web.access` and find `user admin`. Use the 64 lowercase hexadecimal characters in column five as the token. Keep tokens out of URLs, repositories, screenshots and tickets.
3. Open [http://127.0.0.1:8088/](http://127.0.0.1:8088/) locally. Enter only the token. The server identifies the account from it.
4. Select `local`. Check connectivity under Nodes and loaded services under Services. Verify the configuration directory and management address under Main configuration.
5. Fresh installs should display Prometheus metrics. Some CPU and memory columns may be empty for unmanaged services. See [Resource monitor](#resource-monitor).

Create separate daily accounts after initial login. Tokens stay in page memory. A full browser reload requires signing in again. The top-right refresh button only refreshes data.

### Access from another computer

The default listener accepts local clients only. Keep the loopback binding and open an SSH tunnel from your workstation.

```sh
ssh -N -o ExitOnForwardFailure=yes \
    -L 127.0.0.1:18088:127.0.0.1:8088 ops@target-host
```

Replace `ops@target-host` with the target account and host. Open [http://127.0.0.1:18088/](http://127.0.0.1:18088/) on the workstation. Only the Web port is forwarded.

For direct LAN access edit `conf/service/master_web.cf` in the existing service block, changing `master_service` to e.g. `master_service = 192.168.1.39|8088`. Verify local IP ownership, restrict sources and protect tokens with trusted HTTPS. The vertical bar is ACL listener syntax. Direct access uses `http://192.168.1.39:8088/`. Reserve plaintext HTTP for isolated testing.

The supervisor creates the socket. Reload listener settings through an independent management channel. Refreshing the browser cannot change them. Instance reloads may affect other services. For external access keep loopback and proxy the root, static files, `/api` and Authorization header via HTTPS. Disable sensitive response caching.

### Build and run independently

After building required ACL libraries and lib_fiber, run from the repository root. Standalone mode supports development, page testing and separate deployment.

```sh
cd app/master/tools/master_web
make -j4
./master_web init "$PWD/master_web.access" /opt/soft/acl-master/var/public/master.sock
MASTER_WEB_ACCESS="$PWD/master_web.access" ./master_web
```

`init` initializes missing access files and refuses overwrite. The running account needs management socket access. Use a separate configuration and address if 8088 is busy.

```sh
MASTER_WEB_ACCESS="$PWD/master_web.access" \
    ./master_web alone /absolute/path/web.cf '127.0.0.1|18088'
```

To install a separately built Web program into an existing instance, verify paths and choose one option from the build directory.

```sh
# Install together
sudo sh setup.sh /opt/soft/acl-master

# Alternatively install separately and let an existing instance scan the service
sudo env MASTER_PATH=/opt/soft/acl-master sh setup.sh /opt/soft/master-web
```

For separate installations `MASTER_PATH` controls `conf/service/master_web.cf` placement. The trailing path holds Web binaries, assets, access files and logs. Verify management address and `.deploy` afterward. Standalone processes may lack a verifiable supervising parent, limiting live group operations, subtree moves and instance reloads.

## Instance and file settings

### Standard layout

```text
/opt/soft/acl-master/
├── bin/master_ctl
├── libexec/acl_master
├── sbin/master_web
├── doc/                             Local Markdown manuals
├── conf/
│   ├── main.cf
│   ├── service/master_web.cf
│   ├── resource/
│   ├── web/                         Pages, icons, scripts and styles
│   ├── master_web.access            Nodes, users and startup allowlist
│   ├── master_web.access.deploy     Groups, deployment, approvals, checks and proxies
│   └── master_web.access.rollout    Optional release retention and notifications
└── var/
    ├── public/master.sock           Daemon management socket
    ├── public/monitor.sock          master_monitor receiver
    └── log/                         Service logs
```

Use these snippets for comparison or targeted edits. Keep other settings and avoid replacing entire files.

**Main configuration `conf/main.cf`**

```ini
service_directory = /opt/soft/acl-master/conf/service
resource_group_directory = /opt/soft/acl-master/conf/resource
manage_addr = /opt/soft/acl-master/var/public/master.sock
resource_prometheus = 1
```

**Inside the Web service block in `conf/service/master_web.cf`**

```ini
master_type = sock
master_service = 127.0.0.1|8088
master_command = /opt/soft/acl-master/sbin/master_web
master_maxproc = 1
master_prefork = 1
master_log = /opt/soft/acl-master/var/log/master_web.log
web_root = /opt/soft/acl-master/conf/web
web_doc_root = /opt/soft/acl-master/doc
web_access_file = /opt/soft/acl-master/conf/master_web.access
```

`master_service` serves browsers and `manage_addr` is the daemon management endpoint. Changing Web listeners requires no external daemon access. Environment variable `MASTER_WEB_ACCESS` overrides `web_access_file`. The fallback is `master_web.access` in the working directory.

### Static files and updates

Source directory `tools/master_web/web/` contains `index.html`, `app.js`, `en.js`, `help.js`, `markdown-it.min.js`, `style.css` and `logo.svg`. Fixed routes read them directly. Refresh after editing. Source builds default to adjacent `web/`. Programs installed in `sbin/` default to `conf/web/` under the installation root.

Upgrades retain explicit legacy paths such as `/opt/soft/acl-master/web`. Verify asset placement, adjust `web_root` if needed and reload Web service settings. Use a separate protected absolute directory for custom pages to avoid package overwrites. Keep tokens, private keys and backups outside the static root.

### File permissions and activation

| File | When read | Notes |
| --- | --- | --- |
| `master_web.access` | Every API request | Regular file owned by root or runtime user. Prefer 0600. Sign in again after authorization changes to refresh menus. |
| `.deploy`, `.rollout` | Relevant requests or background tasks | Append suffixes to the complete access filename. Apply equally restrictive permissions. |
| `main.cf` | Daemon load or reload | Instance reloads may replace multiple services’ processes. Check other pending edits first. |
| Service and group files | Depends on save, live application or release | Runtime user needs directory read/write rights. Use trusted directories without symlinks, multiple hard links or group or other write access. |
| Static assets | Next request | Content edits require no rebuild or restart. Directory changes require service configuration updates. |

Access files and parent directories control administrative authority. Template `fiber_owner` defaults to root, so startup command edits can affect host security. Restrict global administrators and keep management private. Back up before manual edits. Prepare files in the same trusted directory, check permissions and replace atomically. Keep a separate host access channel in case syntax errors block all logins.

## Users and roles

### Access file format

`master_web.access` has one whitespace-separated record per line. Start separate comment lines with `#`. **Keep the generated access file.** Use these examples only as templates. Replace placeholders including brackets with distinct tokens.

```text
node local /opt/soft/acl-master/var/public/master.sock
user admin admin * <KEEP_EXISTING_ADMIN_TOKEN>
user watch monitor local <MONITOR_TOKEN>
user mailops operator,resource_admin local <MAIL_OPERATIONS_TOKEN> read
user bob viewer,reviewer * <REVIEW_TOKEN>
service local mail/read /opt/soft/acl-master/conf/service/imap.cf
service local - /opt/soft/acl-master/conf/service/legacy.cf
```

| Record | Format and meaning |
| --- | --- |
| `node` | `node NAME MANAGEMENT_ADDRESS`. Prefer local Unix sockets. |
| `user` | `user ACCOUNT ROLES NODES TOKEN [GROUPS]`. Separate values with commas without spaces. Nodes and groups allow `*`. Omitted groups mean all. |
| `service` | `service NODE FULL_GROUP_PATH ABSOLUTE_CONFIG_PATH`. Use `-` for ungrouped services. Used for authorization and starting stopped services. |

Specify **names** like `read` for user scope, including descendants. Supply **paths** like `mail/read` for the startup list. Here `mailops` can manage the `read` branch only, excluding ungrouped services.

Give each account a unique token of 64 lowercase hexadecimal characters. Generate manually with `openssl rand -hex 32` on a trusted terminal. Account and node names must also be unique. Avoid assuming shell quoting or escaping for paths containing whitespace.

### Roles and menus

The server checks each request. Multiple roles combine permissions within node and group scope.

| Role | Main permissions |
| --- | --- |
| `viewer` | Overview, service and resource queries and authorized node status. |
| `monitor` | Basic queries, alerts, history and quota policies. Prometheus requires all groups. |
| `operator` | Basic queries, alerts, policies and service start, stop, reload and restart. |
| `resource_admin` | Basic queries, alerts, policies, live adjustments and resets. File edits require a global administrator. |
| `auditor` | Basic queries, alerts and policies. All-group scope enables resource and Web audits. |
| `admin` | Administration within scope including force stop and signaling. Main configuration requires all groups. |
| `reviewer` | Review releases with `*` for both nodes and groups. Typically combined with `viewer`. Grants no direct execution rights. |
| `config_agent` | Dedicated remote configuration account for one node and all groups. Assign alone and keep separate from human operators. |

A **global administrator** has `admin` and `*` for both nodes and groups. Group, configuration and user management and release execution require global rights. Even with one node, `local` and `*` grant different permissions.

### Manage accounts in the UI

1. As global administrator open Users & roles and create a user. Supply name, roles, nodes and groups. Prefer `viewer` or `monitor` for read-only users.
2. Save the returned token immediately and deliver securely. The user list never redisplays original tokens.
3. Sign in as the new user and verify visibility. For example assign `operator,resource_admin` and `read` to mail operations. Confirm read services are visible and unrelated branches hidden.
4. Edit permissions to change scope, rotate tokens to revoke older ones or delete accounts. Old tokens fail on the next request. Sign in again after permission changes.
5. The current user cannot edit their own account in the UI. Verify access for another global administrator first. Maintain `reviewer` and `config_agent` in the server access file.

## Workspace

The top bar switches nodes, language and refresh intervals. Default refresh is five seconds. Alternatives are manual, 15 seconds or one minute. Refresh pauses when hidden, during dialogs or while requests run. Language changes preserve configuration keys, node IDs and audit text.

Filter lists by keyword. Click Help beside a parameter for meaning and units. Drag dialog titles to move them and borders to resize. Long content scrolls within the body.

### Online help

After signing in, choose **Online help** in the sidebar or the book icon in the desktop toolbar. Open a manual from the index or document list. Use **On this page** to jump to a section. Switching languages opens the matching edition of the current manual. If a translation is missing, the available edition appears with a notice.

Help reads local Markdown files from `/opt/soft/acl-master/doc` even when the selected management node is offline. Set `web_doc_root` to another trusted absolute directory if needed. Store only material suitable for all console users. Pair `name.md` with `name_EN.md`. The reader pauses automatic polling. Use the toolbar refresh button after replacing files. When upgrading, update the Web binary and assets together, including `help.js` and `markdown-it.min.js`.

### Overview

Verify the node first. Review service, worker, group and alert cards and click through to their pages. Without alert access a card may show running services.

CPU and memory trends aggregate services over the latest 60 page samples. Selected services and recent active alerts appear below. Missing samples limit coverage. These totals may differ from host load. Use external time-series monitoring for long-term trends.

### Services

Search by name, path, group or PID. Open Details to inspect configuration path, status, processes and membership. Confirm node, path and process count before acting.

| Action | When to use and what to verify |
| --- | --- |
| Start | Start a registered stopped service. Check authorization, listeners and processes. |
| Stop | Request a normal stop. Check the startup list first to ensure Web restart is possible. |
| Reload | Ask workers to reread supported settings. Behavior depends on implementation. |
| Restart | Replace processes, potentially interrupting requests. Verify PIDs, prefork count and application probes. |
| Force stop or signal | Administrative troubleshooting. Confirm signal and consequences to avoid unintended termination or lost requests. |
| Resource settings or group assignment | Edit defaults or membership. Availability depends on node capabilities, permission and release policy. |

**Why is Start missing after stopping?** acl_master discovers running services automatically. Stopped services lack live membership evidence. Even administrators can start only paths registered by `service` records. No separate `.configs` list is needed. Reconcile the startup list with actual group paths after migrations.

Under supervision the backend identifies itself by full configuration path and worker PID. It blocks Web stop, force stop, signaling and live migration of itself. Restart and reload may interrupt connections. Keep master_ctl or host access available for maintenance.

### Resource monitor

1. Switch between all levels, groups, services and workers. In the full tree use arrows to expand or collapse branches, or expand or collapse everything.
2. Inspect process counts, CPU, memory, tasks, OOM events and cgroup paths in Details. Parent usage includes descendants. Avoid double counting.
3. Distinguish configured values, local runtime caps and effective hierarchical limits. The effective cap reflects the lowest visible limit. Other members also share parent capacity.
4. For supported local services open Resource settings. Supply service and worker caps, thresholds and membership. CPU 100% represents one logical core. Use `512M` or `2G` for memory. Plain numbers mean bytes.
5. Default to Save & apply now. Review preflight results and differences before confirming. After Save only use Pending to apply later. Save and restart is available for authorized direct releases.

For example cap IMAP at 120% CPU and 512M with 80% and 320M per worker. Two busy workers face both constraints. Service-only quotas typically produce no separate worker rows. Startup settings such as `master_oom_score_adj` require restarting the affected service.

**Verify changes**

Wait for the next sample. Compare PIDs and runtime caps. For overrides check policies, for ancestor limits inspect parents, and for pending changes compare disk and bindings. Avoid clearing all policies just to remove a badge.

### Resource groups

Global administrators in locally supervised mode should compare `resource_group_directory` in main configuration with the group directory in `master_web.access.deploy`.

```text
groups local /opt/soft/acl-master/conf/resource
```

Both must resolve to the same real directory outside service scanning. Supported Linux nodes show live management status. Otherwise check whether saving only updates disk before considering an instance reload.

**Example 1. Create a hierarchy and assign services**

1. Create root `mail` with 300% CPU and 2G. Create `read` under `mail` with 200% CPU and 1G.
2. Expand Ungrouped, find IMAP, open group assignment and choose `read`. Confirm live migration and save after preflight.
3. Expand `mail → read` to verify membership. Compare actual and configured groups. A group name saved on disk still needs activation.
4. After changing group quotas inspect the group and descendants. Empty groups may remain idle until a first binding creates kernel directories.

**Example 2. Move a subtree or several services**

| Goal | Action |
| --- | --- |
| Move `read` and all descendants under another parent | On `read` choose the whole-group move, select a parent or promote to root, verify affected services and execute. The subtree stays intact. |
| Collect services from different groups | Select services and start a batch move. Choose a group or remove membership, check names, count and differences, then submit. Group structure stays intact. |

Group names are unique per instance. Maximum depth is 16. Parents cannot move under descendants. Batches allow 32 services. Checking a group selects eligible descendants matching current filters. Selections may survive collapse and refresh. Verify the final list. Follow required approval, custom deployment or alternative procedures for ineligible targets.

Processes move sequentially. Old allocations may remain charged to the source until freed. Check actual membership, new allocations and runtime caps. Before group deletion move members and children, clear related overrides and resolve references. See the [resource management guide](resource_management_EN.md).

### Quota policies

A new installation usually shows zero overrides. This means no online adjustments are visible to you on this node. Base limits from configuration files are not listed here. Open Resource monitor to check current limits.

In Resource monitor choose Adjust limits for a bound group, service or isolated worker. Supply only changed fields and record a reason. Inspect layers, expiry and restoration in Quota policies.

| Mode | Targets | Typical use |
| --- | --- | --- |
| Temporary | Groups, services, isolated workers | Test a cap for the current binding. |
| Permanent | Groups and services | Persistent override restored after restart without editing base files. |
| Timed | Groups, services, isolated workers | Handle peaks. With 1800 seconds restoration starts after half an hour. |

Field precedence is timed, temporary, permanent, base. Each target shares one timed deadline across fields. PID policies expire with the process. Unsafe reductions retry later. Check memory, swap and tasks.

Reset a single layer if appropriate. **Resetting all also removes permanent overrides.** Record previous values first.

## Monitoring and audit

### Alerts

Active alerts show outstanding breaches. History includes breaches, recoveries and OOM. Filter by group, path, process or metric. Inspect time, threshold, usage and event deltas in Details.

Enable thresholds and OOM events in Resource settings. Equivalent settings for an existing service block follow. Adapt the receiver address.

```ini
master_memory_max = 512M
master_alert_memory_percent = 85
master_alert_oom = yes
master_alert_notify_addr = /opt/soft/acl-master/var/public/monitor.sock
```

Percentages require matching local limits. Two consecutive samples at or above threshold normally trigger an alert and two below clear it. OOM is a discrete kernel event. One incident may appear at multiple levels. Check local OOM counters, victim service kills and new PIDs together.

In `main.cf` use `resource_history_limit` and `resource_history_ttl` for count and age. Defaults are 256 events without age expiry. `7d` limits history to seven days within the count cap. Delivery and queries operate independently.

### Prometheus

master_web fetches `GET /metrics` directly from the node without requiring a Prometheus server. Search by Chinese or English display name, raw name or labels. Use Help for units and meaning, Details for samples and text export for the complete scrape.

Fresh packages enable this from 3.5.5-11. After upgrading a disabled installation edit `conf/main.cf` to set `resource_prometheus = 1`. Check pending changes, reload the intended instance and retry detection. Verify locally as below. Confirm the installation path and assess interruption risk before reloading.

```sh
# Only after editing main.cf and confirming reload is acceptable
sudo sh /opt/soft/acl-master/sh/master.sh reload

# Use this command for a read-only metrics check
sudo curl -fsS --unix-socket /opt/soft/acl-master/var/public/master.sock \
    http://localhost/metrics | head
```

If online with export disabled, follow the main configuration guidance. If enabled without samples check loaded groups or services. Use external collection for long-term trends. Restrict remote access to metrics because the management listener also controls services.

### Audit log

| View | Questions |
| --- | --- |
| Resource audit | What changed, on which target, from which values to which limits and when did it expire or revert? |
| Web operations | Which account, client address, node, action and result? |
| Migration transactions | Did a subtree or batch move finish? Which transaction, rollback or recovery occurred? |

Locate by time and service path, then confirm the final transaction record. Status 102 means registered only. For uncertain results inspect destination, running limits and files. Avoid repeating writes immediately after disconnect.

Web audit appends to `.audit` beside the access file. The UI shows recent node records. Archive externally for retention. acl_master stores resource audit separately. Check release details for approvals and outcomes.

## Main configuration and file management

### Main configuration

Main configuration displays **running settings** returned by acl_master, including configuration and service directories, management address, PID file, logs and resource switches. This read-only view depends on the fields available from the daemon version.

Edit the saved `main.cf` via ID `main` under Configuration. Saving may leave runtime values unchanged. Schedule a daemon reload and verify afterward in Main configuration.

### Configuration

Global administrators discover main and loaded service configurations through the local Unix socket, including external directories by full path. Files must be trusted UTF-8 regular files up to 256 KiB each.

**Edit and save**

1. Search by ID or path. Verify node, full path, current revision and available release actions.
2. Edit individual fields in parameter view. Help shows original keys, meaning and examples. Use raw editing to add or remove lines or change comments.
3. Validate parameters. Built-in checks cover service type, prefork and process limits, quotas, thresholds, group names and retention. Verify application options, port availability and external behavior separately.
4. Preview differences and inspect additions, changes and deletions line by line. Save, publish or add to a release. Prefer Resource settings for quota-only preflight and application.
5. Check the saved revision and runtime state according to activation method. On 409 preserve the draft, reread the current file and merge.

**Backups and rollback**

Back up the current file to snapshot disk. Select a historical comparison source, review differences and confirm rollback or release that version according to policy. Saves and rollbacks automatically back up originals and abort on backup failure. Ordinary rollback restores only disk content.

Revisions and write locks reduce conflicts. Commits use same-directory temporary files and atomic replacement. External editors ignore Web locks. Avoid concurrent edits during deployment. Verify replacement permissions in environments relying on extended attributes or file ACLs.

### Deployment policy

Configure `conf/master_web.access.deploy` as needed. This example authorizes direct restart deployment only for `imap`. Match the displayed ID and avoid duplicate `groups` entries.

```text
groups local /opt/soft/acl-master/conf/resource
keep local 30 14
publish local imap
health local imap 127.0.0.1:143 90 85 1 0
```

- `keep local 30 14` keeps up to 30 backups per file within 14 days. Either constraint may prune records. Zero disables that dimension. Reading versions, backing up or successfully writing can trigger cleanup.
- `publish local imap` permits deployment with restart for loaded services with healthy preforked workers and explicit positive `master_prefork` in the candidate. Checks cover old PID exit, new counts and PID stability. Verify application health separately.
- `health` defines deployment checks. Here local port 143 must connect on the target, CPU and memory must stay below 90% and 85% of quota, and observation permits no new OOM or sampled worker exits. Set percentages to zero for missing limits.
- Files without deployment rules typically allow saving only. Plan separate activation for the console itself, on-demand services, listener changes and main configuration reloads. A service restart may be insufficient.

For custom activation and application checks choose `apply`, e.g. `apply local main /opt/ops/check-master`. Configure only one of `publish` and `apply` per file. Requires supported Linux with glibc 2.34 or later.

Administrators preinstall a trusted absolute executable. On `publish` it loads and verifies the candidate. On `rollback` it reloads and verifies the restored file. Exit 0 succeeds. Nonzero or a timeout around ten seconds fails. Log independently and support repeated rollbacks. The browser cannot specify arbitrary commands. Consider a standalone console for daemon reloads.

## Releases

Release history is usually empty after installation. As an administrator, click **Select configuration** and choose a file marked **Restart service** or **Node deployment script**. Edit the file and preview the changes to reveal **Add to release**. If all files show **Save only**, check the [deployment policy](#deployment-policy).

### Approval rules

Register a reviewer with a distinct token on the controller. Skip this addition if `bob` already exists.

```text
user bob viewer,reviewer * <REVIEW_TOKEN>
```

Where `publish local imap` already exists in the controller’s `.deploy`, add this rule.

```text
approve local imap bob
```

The designated reviewer must approve this configuration. Ordinary saves, direct rollback and single-file deployment cannot bypass it. Omit trailing `bob` to allow another eligible global administrator or reviewer. Submitters cannot approve their own requests. One reviewer must satisfy every target’s rules.

Reviewers can read raw files and diffs. Verify data scope first. Protect policy files and management sockets with host permissions.

### Manual batch and canary releases

For three authorized deployment targets, release one first and verify before the remaining two.

1. Edit and preview each diff under Configuration and add it to a release. Switch nodes as needed. Re-adding a node and ID replaces that draft.
2. Inspect pending targets and order and add a description. Maximum 32 items and 2 MiB total request. Unsubmitted drafts exist only in browser memory. Reload or logout discards them.
3. Select manual progression with one initial target. Another account approves by default. Under enforced node policies, any target requiring approval makes the entire release subject to approval.
4. In Releases the reviewer opens details and checks each node, revision, diff and health policy before approving or rejecting. Resubmit changes to submitted content.
5. **Approval does not start deployment.** A global administrator starts the first batch and confirms observation begins. Check services, resources, alerts and actual application behavior.
6. Proceed after verification or roll back the initial batch on problems. Check all target states, audit and effective values afterward.

Canaries count configuration targets without splitting traffic. A manual first batch of zero runs all targets consecutively. Manual observation waits for explicit progression.

### Automatic canaries and health checks

Choose automatic progression with pause or rollback on failed health checks at submission.

| Parameter | Range | Example and effect |
| --- | --- | --- |
| Initial batch | Zero to target count minus one | 1 deploys one first. Automatic mode uses regular batch size for zero. |
| Batch size | 1–32 | 2 deploys two at each subsequent step. |
| Observation | 1–300 seconds | 15 observes every batch for 15 seconds, including the final batch. |
| Interval | 0–300 seconds | 5 adds five seconds between batches with checks continuing. |

Each round checks every deployed target on its own node. Specify health rules in this order.

```text
# health NODE CONFIG_ID PROBE CPU_PERCENT MEMORY_PERCENT WATCH_OOM ALLOWED_EXITS
health local api 127.0.0.1:8080/ready 0 0 0 0
health local smtp - 0 80 1 1
```

Probes use local `127.0.0.1` only. A port tests TCP connectivity. A path requests HTTP GET requiring 2xx. `-` disables network probes. Automatic `apply` requires one. Reaching a percentage threshold or missing a required metric fails the check. First successful samples establish OOM and PID baselines.

- **Pause** retains deployed versions. After fixing the cause resume to establish new baselines and observe again, or cancel and roll back deployed items.
- **Rollback** restores completed items in reverse order. Write, activation and startup verification failures trigger rollback even in pause-on-health-failure mode.
- Cross-node deployment and compensation proceed sequentially. Users may briefly see partial updates. Automatic execution and observation hold write locks. Submission acknowledges acceptance only. Check final release status.

### Recovery, retention and notifications

Optionally create `master_web.access.rollout` beside the access file.

```text
keep 200 90
notify 127.0.0.1:9099 /events
```

`keep` limits completed releases by count and age. The example retains up to 200 within 90 days. Paused, running, awaiting approval and manual review records are exempt from ordinary cleanup. Single-file retention in `.deploy` is separate.

`notify` sends approval requests, decisions and deployment outcomes via HTTP POST to a local receiver you provide. Payloads omit configuration bodies and tokens. Acknowledge with 2xx. Failures retry, so deduplicate by `event_id`. Notification failure alone never triggers rollback.

| Path beside access file | Purpose |
| --- | --- |
| `master_web.access.lock` | Serialize related writes. |
| `master_web.access.versions/` | Configuration history by node, ID and original path. |
| `master_web.access.releases/` | Releases, execution progress and recovery records. May contain complete configurations and old versions. |
| `master_web.access.releases/notifications/` | Messages awaiting acknowledgment. |
| `master_web.access.releases/group-backups/` | Group backups requiring separate management. |
| `master_web.access.audit` | Web operations. |

Single-target deployments save transactions before replacement. On restart the console handles unfinished local replacements before interrupted deployments or rollbacks. Restart does not advance pending approval, pending execution, manual observation or paused releases.

When manual verification is required, check connectivity, actual file revisions, deployment programs, service PIDs and application health. Resolve problems and retry recovery checks. The system avoids overwriting files of uncertain identity. Unresolved transactions can block writes. Preserve transaction files and node mappings. Protect potentially sensitive backups and release records as strictly as access files.

## Multiple nodes and remote configuration

### Nodes

The Nodes page lists authorized endpoints. The console queries service lists individually for connectivity and service and worker counts. Use Open node or the top selector. Subsequent operations target the selected node. Edit the controller access file to add or change addresses. The UI displays and selects them.

The **service channel** connects to remote acl_master for services, processes and resources. The **configuration channel** connects to remote master_web for local file operations, validation, backups and releases. Service visibility alone grants no remote file access.

### Adding an east node

Assume the remote master_web listens on `127.0.0.1:8088` with target node `local`. The controller displays it as `east`.

1. Keep existing administrators and `node local` in target `master_web.access`. Add a dedicated agent with a fresh random token. Use the same token in the controller `peer` record.

   ```text
   user deploy config_agent local <REMOTE_AGENT_TOKEN>
   ```

2. On the **controller host** establish a loopback-only tunnel. The SSH user needs target Unix socket access. Select free local ports and keep the tunnel running.

   ```sh
   ssh -N -o ExitOnForwardFailure=yes \
       -L 127.0.0.1:18088:127.0.0.1:8088 \
       -L 127.0.0.1:18190:/opt/soft/acl-master/var/public/master.sock \
       ops@target-host
   ```

3. Add the management address to controller `master_web.access` and authorize appropriate users for `east`.

   ```text
   node east 127.0.0.1:18190
   ```

4. Add the remote mapping to controller `master_web.access.deploy`. Here `local` names the node in the target access file.

   ```text
   peer east 127.0.0.1:18088 local <REMOTE_AGENT_TOKEN>
   ```

5. Sign in again and select `east`. Inspect services, then read a file under Configuration and verify remote identity and expected path. Check target deployment policies and backup rights before writing.

`peer` permits loopback or local Unix sockets only. Protect forwarded ports and credentials because the agent can read and write remote configuration. Multi-hop forwarding is forbidden. Remote failure leaves same-named controller files untouched. Honor separate target approval rules.

## API and source guide

### HTTP endpoints

| Path | Usage |
| --- | --- |
| `GET /` | Login page and console entry. |
| `GET /health` | Returns `ok` for Web availability only. |
| `POST /api` | Send JSON with `Authorization: Bearer <TOKEN>`. Login, status queries and management share this endpoint. |

These are three independent read-only bodies. Send real tokens in headers to keep them out of URLs and access logs.

```json
{"cmd":"session"}
```

```json
{"cmd":"resource_stat","node":"local","group":"read"}
```

```json
{"cmd":"config_read","node":"local","id":"imap"}
```

`session` returns account, roles, scopes and available nodes. Configuration reads return content, current `revision` and version information. Write with the latest `revision`. Successful `metrics` returns Prometheus text. Most other responses are JSON with `status`. Follow current role and target permissions and use Web-specific bodies instead of native daemon requests.

### Source map

| Entry | Focus |
| --- | --- |
| [main.cpp](../tools/master_web/main.cpp), [master_service.cpp](../tools/master_web/master_service.cpp) | Startup modes, static routing, HTTP and deployment recovery. |
| [http_servlet.cpp](../tools/master_web/http_servlet.cpp), [console.cpp](../tools/master_web/console.cpp) | HTTP requests, tokens, roles, scope, target validation, forwarding and audit. |
| [admin.h](../tools/master_web/admin.h), [discovery.h](../tools/master_web/discovery.h), [validation.h](../tools/master_web/validation.h) | Users, file discovery, versions, atomic writes and semantic validation. |
| [groups.h](../tools/master_web/groups.h), [group_moves.h](../tools/master_web/group_moves.h), [live_config.h](../tools/master_web/live_config.h) | Groups, membership, migration preflight and live application. |
| [deployment.h](../tools/master_web/deployment.h), [releases.h](../tools/master_web/releases.h), [journal.h](../tools/master_web/journal.h) | Remote proxy, single-file deployment, releases and recovery. |
| [rollout.h](../tools/master_web/rollout.h), [health.h](../tools/master_web/health.h), [lifecycle.h](../tools/master_web/lifecycle.h) | Automatic progression, health checks, retention and delivery. |
| [web/app.js](../tools/master_web/web/app.js), [web/en.js](../tools/master_web/web/en.js), [web/style.css](../tools/master_web/web/style.css) | Page routing, forms, bilingual help, dialogs and tables. |
| [master_web.cf](../tools/master_web/master_web.cf), [setup.sh](../tools/master_web/setup.sh) | Service template, path substitution and standalone installation. |

## Troubleshooting

| Symptom | First checks |
| --- | --- |
| Connection refused | Check PID, listening IP, port conflicts and network path. On a remote workstation `127.0.0.1` refers to that workstation. Use the forwarded port for tunnels. |
| `/health` works but pages or scripts return 404 | Check `web_root`, directory read access and all static assets. Match page versions to upgraded binaries. |
| Login returns 401 | Verify current console token, revocation and accidental extra characters. |
| Login returns 503 | Check `MASTER_WEB_ACCESS`, `web_access_file`, ownership, modes, duplicate names or tokens, field counts and malformed records. |
| Signed in but offline | Compare `node` address to target `manage_addr`. Check socket, runtime account permissions and tunnel. |
| Missing menus or 403 | Review roles, node and group scope, self-protection and approvals. Grant minimum permissions. |
| Service visible but configuration inaccessible | Check global rights, local Unix socket, full path and file and parent permissions. Remote nodes also need `peer`. |
| Group directory unavailable | Compare `main.cf` setting `resource_group_directory` with `.deploy` entry `groups`. Verify directory existence and read/write access. |
| Limits differ from file | Compare base, runtime, overrides and ancestors. Run live preflight if only saved. |
| Save returns 409 | File or target changed. Preserve draft, reread, compare and merge before writing. |
| Deployment returns 424 | Deployment failed and rollback checks passed. Verify failed item, restored settings, runtime state and application health. |
| Timeout, 503 or only initial record | Check transaction, target audit and disk revision. Ensure no other executor is active before recovery checks. Avoid duplicate deployment. |

### Production readiness checklist

- [ ] Verify console and node access. Restrict management sockets to trusted accounts.
- [ ] Test administrator and ordinary logins separately. Check menus and node and group visibility.
- [ ] Register services needing Web startup after stop. Maintain an independent recovery channel.
- [ ] Test timed changes, restoration and audit on a test service. Verify stable PIDs during live changes.
- [ ] Verify diffs, backups and historical restoration. Check disk and runtime separately.
- [ ] Rehearse approval, first-batch observation, failed health checks and rollback. Verify notification receivers and disk retention.

Further reading includes the [master_web project guide](../tools/master_web/README.md), [management protocol](protocol_EN.md) and [child resource management guide](resource_management_EN.md).
