# master_ctl 命令行使用指南

**简体中文** | [English](master_ctl_EN.md)

`master_ctl` 是 `acl_master` 的管理客户端。它直接连接主进程的管理地址，可以查看运行状态、控制单个服务、调整资源额度、迁移资源组、查询告警与审计。使用命令行无需启动 `master_web`。

## 1. 第一次连接

使用默认安装目录时，先执行三条只读命令。

```sh
/opt/soft/acl-master/bin/master_ctl -h
sudo /opt/soft/acl-master/bin/master_ctl -a list
sudo /opt/soft/acl-master/bin/master_ctl -a master_config
```

第一条检查本地工具，后两条分别查询服务列表和主进程当前配置。如果同一台机器有多个实例，先从目标实例的 `conf/main.cf` 确认 `manage_addr`，再显式指定 `-s`。核对 `config_directory`、`queue_directory` 以及服务列表，确认连到了预期实例。

下文的 Shell 示例共用以下变量和函数。在同一个终端执行一次即可。已有套接字访问权限的用户可去掉 `sudo`。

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

**服务的唯一标识是列表中 `conf` 的完整路径。** `path` 指向可执行文件。即使两个服务运行相同程序，仍要分别指定各自的配置文件。若列表显示 `/opt/soft/sgate/bin/../conf/sgate-client.cf`，请原样复制，保留 `..`。路径以主进程所在机器为准。

后文假设有两个用于演练的服务。先替换成实际的测试服务路径。各节中的变更命令按需选择，避免将整篇示例作为脚本连续执行。

```sh
svc="$base/conf/service/imap.cf"
other="$base/conf/service/search.cf"
acl_master_command -a stat -f "$svc"
acl_master_command -a stat -f "$other"
```

### 选择管理通道

- 默认 Unix 套接字为 `/opt/soft/acl-master/var/public/master.sock`。安装在其他目录时，`-s` 要跟随实例配置修改。
- 若 `manage_addr` 已配置为 `127.0.0.1:8190`，可执行 `"$ctl" -s 127.0.0.1:8190 -a list`。这里的端口仅作示例。不要把 Web 页面地址或其他服务的监听端口当作主进程管理地址。
- 客户端通过 HTTP 发送 JSON 请求，不经过 Web 登录、角色审批或页面上的防误操作检查。请限制套接字权限和管理端口访问范围。远程运维可登录目标机器后使用本地套接字。
- 在线修改资源配置和迁移要求 Linux 本机 Unix 套接字，调用者须为 root 或与主进程有效用户相同。资源控制依赖 cgroup v2 和相应控制器。在 macOS 上可以管理普通服务，不能据此验证 Linux 资源限制。

## 2. 语法与选项

```text
master_ctl [选项] -a 普通命令 [-f 服务配置全路径]
master_ctl [选项] 资源命令 [目标] [参数...]
master_ctl [选项] -a 资源命令 [-f 服务配置全路径 | -g 组名] [参数...]
master_ctl [-s 管理地址] [-f 服务配置全路径]
```

最后一种形式进入交互模式。普通单次命令请写 `-a list` 等完整形式。直接写 `master_ctl list` 或拼错 `-a` 后面的动作名可能进入交互模式。为兼容不同平台的选项解析，将所有短选项放在位置参数之前。

| 选项 | 作用与范围 |
| --- | --- |
| `-h` | 显示本机版本的用法。交互模式下还可用 `help` 查看动作。 |
| `-v` | 打印客户端内置版本串并退出。安装包版本和服务端能力需另行核对。 |
| `-V` | 展开 `list` 的服务详情。注意大小写。 |
| `-s 地址` | 选择主进程 Unix 套接字或 `主机:端口`。 |
| `-a 动作` | 执行一次命令。资源命令还支持直接写命令名。 |
| `-f 路径` | 指定服务配置全路径，或为交互模式预设服务。 |
| `-g 组名` | 指定资源组。资源命令中与 `-f` 互斥。 |
| `-t 毫秒` | `start`、`reload` 请求等待子进程反馈的时间，默认 0，不等待反馈。 |
| `-e 后缀` | `start`、`restart` 本次使用的可执行文件后缀，含所需的点号。 |
| `-n 信号名` | 配合 `signal` 使用，如 `-n SIGUSR1`。 |
| `-j` | 单次模式下的资源命令输出完整 JSON，可与查询轮询组合。 |
| `-w 秒` | 每次资源查询返回后等待 1～86400 秒再查。按 Ctrl+C 停止。预检查和写操作不能轮询。 |

## 3. 查询服务与主配置

```sh
acl_master_command -a list
acl_master_command -V -a list
acl_master_command -a stat -f "$svc"
acl_master_command -a master_config
```

| 命令 | 如何使用结果 |
| --- | --- |
| `list` | 可快速查看状态、服务名、类型、进程数、运行用户和配置路径。按需启动的服务即使当前进程数为 0，也可能仍在监听。 |
| `-V -a list` | 展开所有服务的进程详情。批量操作前用它核对路径和 PID。 |
| `stat` | 只看指定配置路径，默认显示详情。若无匹配输出，回到 `list` 核对路径和实例。 |
| `master_config` | 查看主进程返回的配置项。重点检查服务扫描目录 `service_directory`、扩展名 `file_exts`、资源组目录 `resource_group_directory`、管理地址 `manage_addr` 和日志 `log_file`。 |

详情中 `proc_max` 是进程上限，`proc_prefork` 是预启动数量，`proc_total` 是当前数量，`proc_avail` 是可用数量。`listen_fd_count` 表示监听描述符数量。进程明细给出 PID 和启动时间。对比迁移前后的 PID 与启动时间，可以判断 Worker 是否更换。

## 4. 管理服务生命周期

以下操作针对一个配置路径。停止、重启和发送信号可能中断请求。特别注意不要选中当前使用的管理服务。

### 启动与重启

```sh
# 服务尚未加载时启动，最多等待 5 秒反馈
acl_master_command -a start -f "$svc" -t 5000
acl_master_command -a stat -f "$svc"
```

`start` 要求配置可读、程序存在，已加载的相同路径会被拒绝。`restart` 重新读取配置并重启服务，目标尚未加载时会尝试启动。

```sh
acl_master_command -a restart -f "$svc"
acl_master_command -a stat -f "$svc"
```

当程序路径为 `/opt/demo/bin/imap`，旁边有准备好的 `imap.new` 时，可用后缀选择该程序。`-e` 直接拼接到程序路径末尾，会替代配置中的默认程序后缀。它不会修改配置文件名，也不会自动更新磁盘上的启动配置。

```sh
acl_master_command -a restart -f "$svc" -e .new
acl_master_command -a stat -f "$svc"
```

### 通知重载与发送信号

```sh
acl_master_command -a reload -f "$svc" -t 3000
```

`reload` 向该服务的子进程发送 SIGHUP。服务能否重读业务配置、能否回报完成状态，取决于程序实现。此操作不会让主进程重新扫描服务目录。要在线更新资源参数，见第 7 节。

返回中的 `proc_count` 是目标进程数，`proc_signaled` 是已发送信号的数量，`proc_ok` 是收到成功反馈的数量。未等待回执时，不能仅凭 `proc_ok=0` 认定发送失败。`-t` 控制服务端等待反馈的时间，客户端连接和读写另有超时。超时后先查状态与日志，再决定是否重试。

`signal` 支持 `SIGINT`、`SIGHUP`、`SIGUSR1` 和 `SIGUSR2`，请使用名称。先确认业务程序对信号的处理方式，未安装处理器的进程可能退出。

```sh
acl_master_command -a signal -f "$svc" -n SIGUSR1
```

### 停止与强制终止

```sh
# 常规停止
acl_master_command -a stop -f "$svc"
acl_master_command -a list
```

`stop` 将服务从活动列表移除，关闭监听与管理通信，由已有子进程完成退出。类型为 `none` 的服务走强制终止流程。列表中消失时，旧进程可能仍在退出。

`kill` 是对仍在管理列表中的服务直接终止子进程的操作。它以服务路径为目标，影响该服务的全部子进程。仅在确定允许中断时单独执行。

```sh
acl_master_command -a kill -f "$svc"
```

两种操作都不会删除配置文件。若配置仍在扫描范围内，主进程下次启动或重新扫描时可能再次加载。手动恢复可用 `start`。

## 5. 资源查询与持续观察

先看全局，再按目标定位。下例中的 `mail`、`read` 是已有组，`1234` 要换成 `resource_list` 中实际列出的独立 Worker PID。还没有资源组时，可先看第 8 节。

```sh
acl_master_command resource_list
acl_master_command resource_stat read
acl_master_command resource_stat "$svc"
acl_master_command resource_stat pid:1234

# 与上面组、服务查询等价的选项写法
acl_master_command -a resource_stat -g read
acl_master_command -a resource_stat -f "$svc"
```

- `resource_list` 不带目标，列出组、服务和独立 Worker。`resource_stat` 查看一个目标，除摘要外还会逐项显示详细字段。
- 组使用名称 `read`，层级路径 `mail/read` 仅用于展示。以 `/` 开头的目标按服务路径解析，`pid:` 后跟正整数。每次只用一种方式指定目标。
- 默认共享服务 cgroup 的进程没有独立 Worker 记录。要观察每个 Worker，可在服务上配置 `worker_cpu_percent` 等默认额度。
- 要区分客户端和主进程的能力，可执行 `acl_master_command -j resource_list`，查看响应中是否提供 `live_config`、`online_groups`、`batch_moves` 等标志。

### 读懂资源表格

| 列 | 解释 |
| --- | --- |
| `KIND`、`STATE` | 目标类型和状态。`active` 表示已绑定，`unmanaged` 表示未纳入资源管理。遇到 `inactive` 或 `unavailable` 时，结合进程数、绑定路径和日志判断。 |
| `SERVICES`、`PROCS` | 服务数和进程数。组详情中的 `direct_services` 只统计直接成员。 |
| `CPU%/LIMIT%` | 采样用量与本层上限，100% 相当于一个逻辑 CPU。`90/150` 对应使用了本层额度的 60%。 |
| `MEM MiB/LIMIT` | 内核记账的内存用量与本层硬上限，文本按 MiB 显示，JSON 中数值以字节计。 |
| `TASKS/LIMIT` | 当前任务数与上限，线程也占用任务额度。 |
| `KILLS` | cgroup 的累计 OOM 击杀计数。比较两次读数或查事件历史判断近期有无新增。 |
| `GROUP / SERVICE CONFIG` | 组路径、服务配置路径和适用时的 PID。 |

`max` 表示本层没有该项硬上限，仍受祖先约束。`-` 表示无可用值。刚启动或刚迁移时，等待两个采样周期再判断 CPU 使用率。父组已经包含子组和下属服务的用量，汇总时不要重复相加。

```sh
# 每次查询完成后等 2 秒，按 Ctrl+C 退出
acl_master_command -w 2 resource_stat "$svc"

# 持续输出 JSON，每轮一个响应对象
acl_master_command -j -w 5 resource_list
```

## 6. 临时、限时与永久调额

先决定这次变更应保存在哪里。

| 需求 | 命令 | 生效方式 |
| --- | --- | --- |
| 应对短期流量高峰 | `resource_set` | 添加或修改指定层的覆盖策略，基础配置文件保持原值。 |
| 撤销某一层调额 | `resource_reset` | 移除该层策略，重新计算有效额度。 |
| 长期修改服务、Worker 默认值或告警阈值 | `resource_config_check`、`resource_config_apply` | 预检查后写入并在线应用基础配置。 |
| 变更服务所属组或整组父级 | 第 8 节迁移命令 | 同步修改配置归属和运行中进程的层级。 |

### 查看和设置策略

以下场景相互独立。变更前先查 `resource_overrides`，记录原策略。覆盖已有策略后，直接删除该层无法找回该层之前的值。

```sh
acl_master_command resource_overrides
acl_master_command resource_overrides "$svc"
acl_master_command resource_stat "$svc"

# 临时将整个服务限制到 1.5 个逻辑 CPU
acl_master_command resource_set "$svc" mode=temporary \
    cpu_percent=150 'reason=peak traffic'
acl_master_command resource_stat "$svc"
acl_master_command resource_reset "$svc" mode=temporary reason=finished
```

```sh
# 限时调整 30 分钟
acl_master_command resource_set "$svc" mode=timed ttl=1800 \
    cpu_percent=180 memory_max=768M reason=promotion
acl_master_command resource_overrides "$svc"

# 若提前结束活动，可手动撤销
acl_master_command resource_reset "$svc" mode=timed reason=ended
```

```sh
# 保存组的永久策略，查询后按需撤销
acl_master_command resource_set read mode=permanent cpu_percent=220
acl_master_command resource_overrides read
acl_master_command resource_reset read mode=permanent

# 只调整一个已隔离的 Worker
acl_master_command resource_set pid:1234 mode=timed ttl=600 cpu_percent=60
acl_master_command resource_stat pid:1234
acl_master_command resource_reset pid:1234 mode=timed
```

同一目标逐字段合并，优先级从高到低为 **限时 → 临时 → 永久 → 基础配置**。例如，限时层只改了 CPU，永久层的内存限制仍然有效。不同层级的组、服务、Worker 则同时受限。

| 模式 | 持续时间与限制 |
| --- | --- |
| `temporary` | `resource_set` 未指定模式和期限时的默认值。主进程重启后消失。 |
| `timed` | `ttl` 为 1～31536000 秒。只传 `ttl` 也会选择此模式。每个目标只有一个限时层，更新期限会影响整层。组和服务的截止时间会保存，停机时间也计入。 |
| `permanent` | 仅适用于组和服务。随策略状态文件保存，主进程重启后恢复。 |
| `all` | 仅用于撤销。**`resource_reset` 省略模式就会清除所有覆盖，包括永久策略。** |

`reason` 最长 256 字节。带空格时在 Shell 中将整个 `key=value` 引起来。同一次请求不要重复参数名。PID 策略随进程退出失效，补拉的进程继承 Worker 默认额度。若到期恢复会使限制低于当前用量，主进程可能暂缓恢复并重试。检查 `resource_overrides` 中的 `pending_restore`，再查实际用量。

### 常用额度字段

| 字段 | 单位和用途 |
| --- | --- |
| `cpu_percent` | CPU 时间上限，正数，可保留两位小数，允许超过 100。 |
| `cpu_period_us`、`cpu_burst_us` | 调度周期和突发额度，单位微秒。周期范围 1000～1000000。需要同层 CPU 上限，突发还依赖内核支持。 |
| `cpu_weight` | 同级竞争时的相对权重，1～10000。单独使用不封顶。 |
| `memory_high`、`memory_max` | 前者触发回收和限速，后者是硬上限。前者不得超过后者。 |
| `memory_swap_max` | Swap 上限，0 表示禁止使用。 |
| `memory_low`、`memory_min` | 内存回收保护，受祖先配置约束。 |
| `memory_oom_group` | `yes` 可能导致整棵子树内多个进程一起被 OOM 终止。 |
| `tasks_max` | 进程与线程总数上限。服务进程池大小另由 `master_maxproc` 控制。 |

容量可写字节数或 `512M`、`2G` 等，按 1024 进制换算。不要统一用 0 表示取消限制。下调内存或任务上限前查看当前用量并留出增长空间，避免回收压力、OOM 或创建线程失败。

## 7. 在线修改基础配置

假设 `read` 组已存在，服务采用默认的 `service` 作用域。希望服务总 CPU 上限为 140%，每个 Worker 上限为 90%，同时设置内存和告警。先预检查。

```sh
acl_master_command resource_config_check "$svc" \
    resource_group=read cpu_percent=140 memory_max=640M \
    worker_cpu_percent=90 worker_memory_max=384M \
    alert_memory_percent=85 alert_oom=yes
```

预检查会解析候选配置，核对进程与容量，可能创建临时候选目录。它不会替换正式文件或迁移进程。检查成功且确认目标无误后，用同一组参数提交。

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

- 服务参数可省略 `master_`。`worker_` 必须保留，表示每个现有及后续 Worker 的默认值。服务总额仍然约束所有 Worker 的合计用量。
- 支持在线更新的字段无需重载主进程或重启子进程。业务参数、CPU 亲和性、`oom_score_adj` 等启动项需要另行处理。已有覆盖策略仍优先生效。
- 若已在编辑器中写好资源字段，可省略变更参数，依次执行 `acl_master_command resource_config_check "$svc"` 和 `acl_master_command resource_config_apply "$svc"`。先留存原文件，直接调用命令行不会生成 Web 配置管理中的版本备份。
- 删除服务配置项可将值设为 `-`，如 `worker_cpu_percent=-`。若同层有依赖该上限的告警阈值或调度周期，应一并处理。清除最后一项 Worker 额度后，已创建的独立目录可能保留。
- 预检查与提交相互独立。若掌握文件的当前修订值，可传入 `revision=修订值` 做并发检查。遇到冲突先重新读取配置。若提示回滚不完整，应核对磁盘文件、运行额度和所属组。

已有资源组也可以按组名预检查并应用基础额度。

```sh
acl_master_command resource_config_check read cpu_percent=240 memory_max=2G
acl_master_command resource_config_apply read cpu_percent=240 memory_max=2G
acl_master_command resource_stat read
```

## 8. 资源组与在线迁移演练

准备两个已加载的测试服务，记下原有归属、额度和 PID。下例假设两个服务原来都未分组，`mail`、`read`、`archive` 三个名称未使用。已存在的组请直接复用，结束时保留原组。

### 创建父子组并更新额度

`main.cf` 需要配置 `resource_group_directory`，例如 `/opt/soft/acl-master/conf/resource`。组文件目录与服务扫描目录分开。在线操作涉及的文件及目录应由主进程运行账号所有，组和其他用户不可写。父组必须已存在，组名在实例内唯一，最多 16 层，不能形成环。

```sh
acl_master_command resource_group_create mail cpu_percent=400 memory_max=4G
acl_master_command resource_group_create read parent=mail \
    cpu_percent=200 memory_max=2G
acl_master_command resource_group_create archive cpu_percent=300 memory_max=3G
acl_master_command resource_group_update read cpu_percent=240
acl_master_command resource_list
```

`resource_group_update` 用于更新组参数。修改父级使用 `resource_group_move`。没有服务的空组可能还没有用量读数。

### 将单个服务加入组

```sh
acl_master_command resource_migrate_check "$svc" group=read
acl_master_command resource_service_move "$svc" group=read
acl_master_command resource_stat "$svc"
acl_master_command -a stat -f "$svc"
```

先看第一条的检查结果，成功后再执行第二条。此时应看到 `mail/read`。换到其他组只需替换 `group=` 的值。`group=-` 表示退出所属组，服务自身额度仍保留。

### 整组迁移

将 `read` 及其子树从 `mail` 下移到 `archive` 下。`check=1` 只做预检查，正式执行时去掉这个参数。

```sh
acl_master_command resource_group_move read parent=archive check=1
acl_master_command resource_group_move read parent=archive
acl_master_command resource_stat read
acl_master_command resource_stat "$svc"
acl_master_command -a stat -f "$svc"
```

预期组路径为 `archive/read`，服务仍直属 `read`，同时受新祖先 `archive` 约束。要提升到顶层，使用 `parent=-`。下面先恢复父级，方便观察下一次迁移。

```sh
acl_master_command resource_group_move read parent=mail check=1
acl_master_command resource_group_move read parent=mail
```

### 批量迁移服务

目标组写在前面，随后依次列出路径，每个路径是单独一个参数。这里将两个服务直属到 `archive`，`read` 本身还在 `mail` 下。

```sh
acl_master_command resource_service_batch archive "$svc" "$other" check=1
acl_master_command resource_service_batch archive "$svc" "$other"
acl_master_command resource_list
acl_master_command -a stat -f "$svc"
acl_master_command -a stat -f "$other"
```

批量迁移最多 32 个服务，整组迁移最多 256 个服务。预检查不锁定资源，正式执行时会重新核实。主进程逐个迁移，多个 PID 的切换时间可能略有差异。

### 验证迁移结果

1. 对照 `stat` 的 PID、启动时间，确认没有因迁移重启 Worker。
2. 用 `resource_stat` 查看新的 `group_path` 和 `cgroup`。在 Linux 上还可执行 `cat /proc/1234/cgroup`，将 1234 换为实际 PID。
3. 比较新旧组的 CPU 用量和新分配的内存。迁移前分配的内存可能继续记在原组，直到释放。旧组仍有读数时先核对进程路径。
4. 保存返回的 `transaction`，用第 9 节的审计命令确认最终结果。

### 恢复与删除空组

仅当演练前两项服务均未分组时，才按以下步骤恢复。若原先属于不同组，请逐项迁回各自的原组。先核对组下没有其他服务、子组、配置引用或策略，再由叶到根删除本次新建的组。

```sh
acl_master_command resource_service_batch - "$svc" "$other" check=1
acl_master_command resource_service_batch - "$svc" "$other"
acl_master_command resource_list
acl_master_command resource_group_delete read
acl_master_command resource_group_delete mail
acl_master_command resource_group_delete archive
acl_master_command resource_list
```

## 9. 告警、历史与操作审计

| 命令 | 适合回答的问题 |
| --- | --- |
| `resource_alerts` | 哪些阈值告警仍未恢复？ |
| `resource_history` | 何时超限、恢复或发生 OOM？ |
| `resource_overrides` | 哪些额度仍被策略覆盖？是否等待恢复？ |
| `resource_audit` | 哪次资源操作改变了额度或归属？执行结果如何？ |

四个命令省略目标时查询全部记录，提供组名、服务配置路径或 `pid:数字` 时按目标过滤。查看组记录时，若要定位具体服务，可再按服务路径查询。

```sh
acl_master_command resource_alerts
acl_master_command resource_history "$svc"
acl_master_command -j -a resource_history -f "$svc"
acl_master_command resource_overrides "$svc"
acl_master_command resource_audit "$svc"
acl_master_command resource_audit tx:config-1700000000-1234-1
```

最后一条要将 `tx:` 后的内容换成实际事务号。`102 prepared` 表示操作已登记，需继续查最终结果。超时后不要立即重复提交。整组和批量迁移的恢复日志位于 `config_directory/.resource-move`，出现恢复冲突时保留文件并检查主进程日志。

### 如何判断内存异常

- `alert_cpu_percent`、`alert_memory_percent`、`alert_tasks_percent` 按本层相应额度计算，阈值 1～100，0 关闭。比如 CPU 上限 200%，阈值 80%，用量达到约 160% 时达到阈值。
- 连续两次采样达到阈值记录 `high`，连续两次低于阈值记录 `recovered`。`resource_alerts` 为空仍可在历史中查到恢复记录。
- 启用 `alert_oom` 后，`oom` 事件进入历史。文本中的 `OOM/KILL` 是本次 OOM 和击杀计数增量，`local=` 是本层 OOM 增量。结合祖先组和服务记录定位触发层级。只看到 PID 变化不足以认定 OOM。
- 历史记录受数量和保存期限限制。主进程在 `queue_directory` 中保存 `resource-alerts.jsonl` 等历史文件，`resource-policy.state` 保存持久化策略及近期资源审计。`resource_audit` 的范围是资源操作，普通服务操作还应查主进程日志。

## 10. 交互模式

不指定动作即可进入提示符。

```sh
sudo "$ctl" -s "$sock" -f "$svc"
```

以下内容逐行输入，使用实际路径。交互解析器按空白分词，不展开 Shell 变量。参数中包含空格时，优先使用前面的单次命令。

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

| 交互命令 | 快捷键 | 行为 |
| --- | --- | --- |
| `help`、`clear` | `h`、`c` | 显示帮助、清理显示。清屏效果取决于编译时的 readline 支持。 |
| `server` | 无 | 查看连接地址。`server 127.0.0.1:8190` 切换目标。没有有效端口会自动追加 `:8290`，切换 Unix 套接字请退出后用 `-s` 重新进入。 |
| `set 路径 [毫秒]` | 无 | 设置当前服务路径和可选等待时间，只改变当前会话。 |
| `timeout 3000` | `t` | 调整后续启动、重载的等待时间。 |
| `verbose` | `v` | 切换列表详细显示。 |
| `list`、`stat [路径]` | `l`、`s` | 查看全部服务或当前服务。 |
| `start`、`restart`、`stop`、`kill` | 无 | 可带服务路径，省略时使用当前路径。 |
| `reload 路径 3000` | `r` | 重载指定服务并更新会话等待时间。只输入 `reload` 使用已有路径和等待时间。 |
| `signal 路径 SIGUSR1` | `k` | **`k` 表示发送信号**。终止服务必须完整输入 `kill`。 |
| `master_config` | 无 | 查看主进程配置。 |
| `resource_*` | 无 | 直接输入资源命令和位置参数。JSON 和持续轮询请用单次模式的 `-j`、`-w`。 |
| `quit`、`exit` | `q`、`e` | 退出客户端，主进程继续运行。 |

普通服务命令显式给出路径时，会替换后续命令使用的当前路径。`resource_stat` 可省略目标并沿用当前路径。告警、历史、策略和审计命令省略目标时仍查询全部。资源变更始终要显式给出目标。切换实例后先重新确认服务路径。

## 11. 脚本调用与排错

普通服务命令即便请求失败也可能返回退出码 0。请检查输出的 `status`、错误信息及操作后的 `stat` 或 `list`。交互提示的 `ok` 也不能代替业务结果。

资源命令检查响应中的 `status` 是否为 200、`data` 是否为数组。单次成功返回 0，失败返回非零。`-j` 在检查业务状态前就会输出 JSON，因此拿到 JSON 后仍要判断结果。下面的示例需要 `jq`，先检查客户端退出码，再提取服务用量。

```sh
if result=$(acl_master_command -j resource_stat "$svc"); then
    printf '%s\n' "$result" | jq -e '
        .data[] | {conf, group_path, state, cpu_usage_percent,
                   cpu_limit_percent, memory_current, memory_max, oom_kill}'
else
    printf '%s\n' "资源查询失败，请核对管理地址和目标路径" >&2
fi
```

| 现象 | 检查步骤 |
| --- | --- |
| `no valid response` 或 `request error` | 先查 `main.cf` 的 `manage_addr`、主进程是否运行以及 `ls -l "$sock"`。若普通查询成功而新命令失败，检查客户端与服务端版本。 |
| `filepath null` 或服务详情空白 | 用 `-a list` 复制 `conf`，单次普通命令用 `-f` 传入。 |
| `expected unique key=value arguments` | 检查重复参数、空值、等号两侧的空格，以及带空格的原因是否整体加引号。 |
| 可查询但不能在线修改 | 核对 Unix 套接字、调用者身份、配置目录归属、文件写权限、cgroup 控制器及委派权限。 |
| 修改配置后额度不符合预期 | 依次核对基础配置、`resource_overrides`、本层上限和祖先共享额度，再查看是否发生 CPU 节流。 |
| 查询不到 Worker | 用 `stat` 核对 PID 是否已变化，再查 `resource_list` 是否有独立 Worker。 |
| 需要 Prometheus 文本 | `-j` 返回管理接口 JSON。启用 `resource_prometheus = 1` 后，使用 `sudo curl -fsS --unix-socket "$sock" http://localhost/metrics` 读取指标。 |

进一步阅读可参考[子进程资源管理设计与配置](resource_management.md)、[master_web 使用指南](master_web.md)和[管理接口协议](protocol.md)。客户端实现见 [main.cpp](../tools/master_ctl/main.cpp) 和 [resource_query.cpp](../tools/master_ctl/resource_query.cpp)。
