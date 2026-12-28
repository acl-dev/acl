# acl_master 的资源组与服务限额

**简体中文** | [English](resource_limits_EN.md)

服务仍以配置文件的完整路径为唯一标识。一个服务最多加入一个直属组。每个组的额度由直属服务和全部子组共享，服务额度由该配置文件启动的全部 worker 及其后代共享。服务以及各级祖先的额度同时生效。未配置资源项的服务沿用原有启动流程，acl_master 自身不加入业务 cgroup。

## 快速配置

在主配置 main.cf 中指定独立的资源组目录。目录内每个普通文件（小写 .cf 或 .conf）定义一个组，不递归、不跟随文件符号链接。不要把它放在服务扫描目录中。

```ini
resource_group_directory = /opt/acl-master/conf/resource
# 可选，默认 /sys/fs/cgroup。此目录需要预先存在并已启用所需控制器。
# resource_cgroup_root = /sys/fs/cgroup/acl-services
```

在 /opt/acl-master/conf/resource/mail.cf 中定义组。组名区分大小写，长度 1～128，可用英文字母、数字、下划线、连字符和点，不能以点开头。

```ini
resource_group = mail_read
resource_cpu_percent = 200
resource_memory_high = 576M
resource_memory_max = 640M
resource_memory_swap_max = 0
resource_tasks_max = 384
```

在已有的 imap.cf 中追加以下配置，保留原来的命令、监听地址、运行用户和进程数。

```ini
master_resource_group = mail_read
master_cpu_percent = 150
master_memory_max = 320M
master_tasks_max = 192
```

在 userdb.cf 中加入同一组。设置较大的权重可以在组内 CPU 竞争时获得更高的调度份额。

```ini
master_resource_group = mail_read
master_cpu_weight = 400
```

即使 imap.cf 运行两个 worker，它们合计的 CPU 额度也是 150%，合计内存上限是 320 MiB。再加上 userdb.cf，整个组仍受 200% 和 640 MiB 的限制。组内各服务的上限之和允许超过组上限。只写 master_resource_group 即可共享组额度。只写 master_memory_max 等服务限额也能独立使用，无需配置组目录。

## 多级资源组

每个组仍使用 resource_group_directory 下的一个独立文件。新增可选字段 `resource_parent`，取值为父组的名称。省略时该组是顶层组，原有组名、服务配置和 cgroup 路径保持不变。文件不用按层级排列，也不需要创建子目录。

以下示例将邮件读取和投递放在同一个总额度内。每段组配置单独保存，服务配置只列出需要追加的资源项。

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
# 服务目录中的 imap.cf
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

- 组名在实例内全局唯一。一个组最多有一个父组。顶层深度为 1，最多 16 层组，不含实例目录和服务叶目录。配置会拒绝缺失父组、无效组名、环路和超深分支，受影响的现有服务在重载时保留上次有效绑定。其他有效分支可继续运行。
- 任意层级都可以同时挂直属服务和子组。服务始终进入独立的 service-* 叶目录。未被服务使用的组显示 inactive，首次有服务绑定时才创建该分支。父组额度没有预先分给各子组。示例中的 read 和 send 最多合用 3 个逻辑 CPU，即使两者各自上限相加为 3.5 核。
- 查询中的限额、利用率和告警阈值都以本层为准。未设置本层上限时仍受祖先限制。需要监控共享配额时，在相应祖先单独配置告警及通知地址。OOM 在触发层级的子树内选择受害进程，父组开启整组 OOM 可能同时影响多个分支。用 local_oom 确认触发层级，用服务的 oom_kill 核对受害者。
- 变更 resource_parent 后向 master 发送 SIGHUP。新 worker 按新路径启动，旧 worker 退出前仍受原分支限制。服务完整配置路径不变。异常重启会递归扫描可信组目录，跨层级识别同一服务的遗留进程并由下向上回收空目录。
- `master_ctl resource_stat mail` 返回整个 mail 子树，`master_ctl resource_alerts read` 和 `master_ctl resource_history read` 可查 read 及其后代。仍以组名作为查询参数，表格显示完整路径。服务查询仍使用配置文件绝对路径。组行 services、proc_total 包含全部后代，direct_services 仅统计直属服务。每个组的用量直接读取内核，切勿把父组值与子组值相加。
- 嵌套告警携带事件发生时的 group_path，例如 mail/read/imap_pool。重挂后旧历史仍归原分支。旧版事件没有路径，只归属已记录的组。父组和子组可以独立收到同一次 OOM 的计数。

## 配置项

下表中的后缀在组文件加 `resource_` 前缀，在服务文件加 `master_` 前缀。每个键只写一次。不需要的项直接删除，显式写 0 的含义取决于具体字段。

| 后缀 | 含义 | cgroup v2 文件 |
|---|---|---|
| cpu_percent | 正数，最多两位小数。100 表示一个逻辑 CPU，可超过 100 | cpu.max |
| cpu_period_us | 周期 1000～1000000 微秒，默认 100000 | cpu.max |
| cpu_burst_us | 突发额度，默认 0，不能超过周期配额。非零值需要内核支持 | cpu.max.burst |
| cpu_weight | 同层竞争权重 1～10000，默认 100 | cpu.weight |
| memory_max | 正数，内存硬限制，触顶可能发生 OOM | memory.max |
| memory_high | 内存回收和限速阈值，不得超过同级硬限制 | memory.high |
| memory_swap_max | Swap 上限，0 禁止使用 | memory.swap.max |
| memory_low / memory_min | 尽力保护 / 硬保护，实际效果取决于祖先组设置 | memory.low / memory.min |
| memory_oom_group | yes 或 no，默认 no。组上开启会扩大 OOM 时可能被终止的范围 | memory.oom.group |
| tasks_max | 正整数，统计进程和线程。master_maxproc 仍单独控制 worker 数量 | pids.max |

容量可写整数（字节）、128K、256M、2G、128KiB、256MiB、2GiB，按 1024 进制换算。cpu_period_us 和 cpu_burst_us 依赖同级 cpu_percent。周期配额为百分比乘以周期再除以 100，向下取整后至少 1000 微秒。

服务还可以设置 `master_cpu_affinity = 0,2-4`。列表不能重复或超出 master 允许的 CPU 集合，编号需小于编译平台的 CPU_SETSIZE。仅配置亲和性时不创建 cgroup。Go 等运行时参数继续用现有的 `master_envs = GOMAXPROCS|1,GOMEMLIMIT|100MiB`。

## 单个 worker 限额

在服务配置中使用 `master_` 设置总额，使用 `master_worker_` 加上表的同一后缀设置每个 worker 的限额。以下配置允许一个 worker 占用最多 80% 的单核 CPU 和 192 MiB 内存，所有 worker 合计最多使用 120% 和 320 MiB。祖先组的限制同时生效。各上限均为共享资源的使用上限，不保证为每个 worker 预留相应容量。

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

- 默认 `master_resource_scope = service`。没有 worker 限额或 worker OOM 监控时，旧服务的目录、查询行和指标标签不变。可只写 worker 限额。另一种简写是设置 `master_resource_scope = process`，此时已有的 `master_` 限额和资源告警都用于每个 worker，至少要有一项限额，不与 `master_worker_` 限额混用。
- 每个 worker 启动前创建独立的 `service-…/worker-…` 子目录。worker 的线程和派生进程共享该目录的额度。任务上限限制 fork 和线程创建，worker 数量仍用 master_maxproc 控制。CPU 亲和性和 OOM 评分沿用原服务配置。退出后仍有派生进程时，目录保留到清空，服务总量仍包含这些进程。
- 同一服务目录切换是否启用 worker 层时，先停止该服务，待旧进程退出后以新配置启动。运行中直接切换会被拒绝，旧绑定继续生效。同层级重载时，服务共享上限立即更新，worker 上限与告警策略随新进程生效。新 worker 使用独立目录和计数器，包含 OOM 后自动补拉的进程。
- worker 各项告警只按自身额度判定，通知地址和收件人分别用 `master_worker_alert_notify_addr`、`master_worker_alert_notify_recipients` 覆盖，省略时沿用服务的资源通知设置。通知表单外层 pid 仍为 0，info 携带 `scope=worker` 和 `worker_pid=1234`，master_monitor 转发的 JSON 中 kind 为 worker，pid 为进程号。
- 按服务全路径查询包含服务和对应的 worker，按组查询包含子树内的 worker。可用以下命令只查某个 PID。退出后实时行随之移除，历史按原保留策略保存。PID 可能复用，排查历史时结合 conf 和 timestamp。

```sh
master_ctl resource_stat pid:1234
master_ctl resource_alerts pid:1234
master_ctl resource_history pid:1234
```

## 不重启进程调整运行时额度

在 Linux cgroup v2 上，使用 `resource_set` 修改已经绑定的某个资源组、服务或独立 worker。每次操作只匹配一个目标，不发送信号，不迁移进程，不重写配置文件。管理地址拥有写权限，应限制管理套接字的访问权限或仅对可信管理网络开放。

```sh
# 组名精确匹配，适用于任意层级的资源组
master_ctl resource_set mail_read cpu_percent=150 memory_max=512M

# 服务全路径对应共享额度
master_ctl resource_set /opt/acl-master/conf/service/imap.cf cpu_percent=100 tasks_max=96

# 仅调整当前 worker 的额度
master_ctl resource_set pid:1234 cpu_percent=50 memory_max=160M
master_ctl -j resource_stat pid:1234

# 分别恢复到各自已加载的配置
master_ctl resource_reset pid:1234
master_ctl resource_reset /opt/acl-master/conf/service/imap.cf
master_ctl resource_reset mail_read
```

- 也支持交互模式、`-a resource_set -g 组名`、`-a resource_set -f 服务配置绝对路径`、JSON 输出和对应的 resource_reset。写操作禁止使用轮询。使用 PID 前先确认它仍属于预期服务，进程号可能复用。
- 参数采用限额表的后缀。只修改指定字段。只改 cpu_percent 时保留原周期，修改 cpu_period_us 时需一并指定 cpu_percent。CPU 突发值、内存高水位与合并后的上限一起校验。调整不改变组关系、worker 隔离模式、CPU 亲和性、OOM 评分或告警策略。
- 依赖已启用的控制器。尚未绑定 cgroup 的服务、空组或没有独立目录的 worker 无法直接调额。组的额度由整个子树共享，调大子级仍可能被祖先限流。支持旧式只有服务总额的配置。
- 成功响应返回该目标的最新详情。`runtime_override=1` 表示有运行时覆盖。告警和 Prometheus 使用当前内核限额，CPU 速率及连续采样的告警需等待新的采样窗口。计数器继续累计。
- `resource_reset` 恢复目标上全部运行时改动，使用最近成功加载的配置，不重新读取磁盘。绑定释放、重新加载相应配置或 master 重启后，临时值不再保证保留。单个 worker 退出后覆盖失效，新进程使用配置中的 worker 默认额度。单个 worker 补拉不会清除服务共享额度的调整。长期调整使用 mode=permanent。
- 设置和恢复都会检查当前内存、Swap 与任务用量，低于当前用量的硬限制会被拒绝。检查与内核写入之间仍可能有新分配，缩容前应预留余量。调整 memory_high 可能引发回收和延迟。多字段写入先校验再逐项执行，内核拒绝时按相反顺序尝试还原，无法提供跨文件原子性。若提示回滚失败，应立即用 resource_stat 核对内核值。
- 在隔离 Linux 虚拟机中从 app/master 目录运行 `sudo python3 -B tests/resource_live.py daemon/acl_master tools/master_ctl/master_ctl`，验证逐级限流、PID 保持、恢复、错误处理和进程补拉。

## 额度持久化、到期恢复与审计

原来的 resource_set 命令默认使用 temporary。新增参数放在目标之后，与额度字段并列。服务使用配置文件全路径，组使用全局唯一组名。无需修改 main.cf 或原服务配置。

| 模式 | 生命周期 | 可用目标 |
|---|---|---|
| temporary | 当前绑定有效，重新加载该绑定或重启 master 后清除 | 组、服务、独立 worker |
| permanent | 保存在实例队列目录，配置重载、服务重建、master 重启后重新应用 | 组、服务 |
| timed | 必须提供 ttl，单位秒，范围 1 至 31536000。仅指定 ttl 也可自动选择此模式 | 组、服务、独立 worker |

```sh
# 永久设置共享额度，留下变更原因
master_ctl resource_set mail_read mode=permanent memory_max=768M reason=capacity-321
# 高峰期临时扩大一小时
master_ctl resource_set mail_read ttl=3600 memory_max=1G reason=peak
# 单独限制一个 worker 十分钟
master_ctl resource_set pid:1234 mode=timed ttl=600 cpu_percent=30
# 查看全部覆盖或指定目标，检查当前内核限额
master_ctl resource_overrides
master_ctl -j resource_overrides mail_read
master_ctl resource_stat mail_read
# 提前取消限时层，保留永久层
master_ctl resource_reset mail_read mode=timed reason=peak-ended
# 查询该组最近变更和服务变更
master_ctl resource_audit mail_read
master_ctl -j resource_audit /opt/acl-master/conf/service/imap.cf
# 删除指定目标的全部覆盖，恢复配置
master_ctl resource_reset mail_read
```

- 同一目标按配置、永久、临时、限时的顺序逐层合并。同一字段以后层为准。每层的重复设置只更新指定字段。一个目标仅有一个限时层，再次设置 ttl 会更新整层的截止时间。若原来已配置永久值，限时层到期后回到仍有效的临时值或永久值。所有上层 cgroup 仍然约束实际用量。
- resource_reset 可以指定 mode=temporary、permanent、timed，仅删除对应层。省略 mode 或使用 all 会清除该目标全部覆盖。可按保存的标识删除已下线目标的策略。重用组名或服务配置路径前，先检查是否遗留策略。PID 可能复用，worker 的临时和限时额度随 worker 退出失效，不能按 PID 永久保存。
- resource_overrides 返回每层的 key=value 字符串和 expires_at（Unix 秒，0 表示没有截止时间）。详情中 override_mode 表示最高有效层。使用 resource_stat 检查内核最终值。组和服务保存绝对截止时间，停机时间也计入有效期。运行时同时检查经过时间，降低系统时钟回拨的影响，恢复重试使用单调时钟。约每秒检查一次。恢复会重新检查用量，若降额不安全则保留当前值，pending_restore 为 1，约每 5 秒重试。请检查内存、Swap 和任务数后释放资源，或经评估调整下层上限。
- resource_audit 按时间倒序列出最近 256 条操作，所有目标共享此上限，先保留再按目标精确筛选。包括设置、重置、到期、失败及重试。source 记录本地套接字的 UID 和 PID、网络对端或 timer。reason 由调用者提供，最多 256 字节，请勿包含敏感数据。before、after 使用控制文件名和额度值，CPU 为配额与周期（微秒），内存为字节，缺省项表示该层未指定。查看实际取整结果请使用 resource_stat。
- 文件 `queue_directory/resource-policy.state` 保存永久和限时策略以及审计记录，权限 0600。临时值和 PID 策略不会从审计记录重新应用。各实例应使用独立且受信任的队列目录。快照使用临时文件、同步与原子替换。写入失败时尝试回滚内核额度并返回 500，未落盘的失败记录可能只存在内存与日志。启动发现文件不可信或格式损坏时，记录错误，仅使用原配置，禁用调整，修复存储后重启。内核控制文件与磁盘快照之间没有跨系统原子事务。需要长期合规留档时请另行归档。
- 隔离 Linux 测试命令为 `sudo python3 -B tests/resource_policy.py daemon/acl_master tools/master_ctl/master_ctl`。覆盖正常及异常重启、离线到期、内存恢复受阻、恢复重试、审计查询及存储失败。

## 组内 OOM 选择

在服务配置中设置 `master_oom_score_adj`（也可以写 `oom_score_adj`，两者不能同时使用）。例如，两个服务都加入 mail_read 组，且组配置保留默认的 `resource_memory_oom_group = no`。

```ini
# imap.cf，内存紧张时优先回收
master_resource_group = mail_read
master_oom_score_adj = 500
```

```ini
# userdb.cf，尽量保留认证进程
master_resource_group = mail_read
master_oom_score_adj = -500
```

- 接受 -1000 至 1000 的整数。正值增加被选中的可能性，负值降低。内核还会考虑进程内存用量等因素，评分不能保证固定顺序。-1000 会排除该进程，避免把组内所有进程都设为 -1000，否则内存耗尽时可能无法释放内存。
- 未配置时继承 master 的值，显式 0 将评分调整量重置为零。每次启动和自动拉起时，worker 在降权和 exec 前写入自己的 /proc/self/oom_score_adj。修改配置后需要重启相应 worker 才生效。可以读取 /proc/PID/oom_score_adj 验证。
- 降低评分可能要求 CAP_SYS_RESOURCE。写入失败会记录错误并终止本次 worker 启动。该字段只能写在服务配置中，单独使用不创建 cgroup，也会影响系统级 OOM 的选择。
- 服务自身先触及独立硬上限时，只能在该服务范围内选择进程。若开启组级整组 OOM，普通负分无法避免同组连带终止。需要严格隔离时请使用独立资源组。

内核说明见 [proc 的 OOM 评分](https://docs.kernel.org/filesystems/proc.html) 和 [cgroup v2 内存控制器](https://docs.kernel.org/admin-guide/cgroup-v2.html#memory)。

## 部署、重载与排查

- 资源控制需要 Linux cgroup v2，master 需要创建子目录、写控制文件并迁移 worker 的权限。选择已授权、可信的父目录。如需继承 systemd 或容器的上级额度，应将 resource_cgroup_root 指向相应委派子树，避免跨出原有资源边界。业务用户不应拥有迁移进程或改写控制文件的权限。
- 在父目录的 cgroup.subtree_control 中核对所需的 cpu、memory 和 pids。master 仅在自己创建或复用的实例目录及下级启用所需控制器。通过日志中的 `resource: 配置全路径 -> cgroup 路径` 或 /proc/PID/cgroup 定位服务。查看 cpu.stat、memory.current、memory.events、pids.current 可核对实际用量。
- 实例目录按 master 配置目录路径生成，服务目录按完整服务配置路径生成。使用绝对路径启动 master。组目录为 group-组名。每个 worker 在降权和 exec 前加入服务目录或独立 worker 子目录，异常拉起时也执行相同步骤。显式请求的限制无法应用时，服务不会以无限制方式启动。非 Linux 平台仍可运行原有未配置限制的服务。
- 修改主配置或组文件后，向 **acl_master 主进程** 发送 SIGHUP 以重新扫描配置。该操作沿用原有服务重启流程，可能更换 worker。仅向业务子进程发送 SIGHUP 不会重读组文件。更新同一路径的组和服务额度会立即影响仍在运行的旧 worker。换组时新 worker 加入新组，旧 worker 退出前仍受旧组限制。
- 重复组名、未知组、无效数值或准备 cgroup 失败时记录错误，保留对应的已运行服务。加载以服务为单位，整个配置目录没有跨服务的原子事务。写入失败时会尝试还原已写入的额度。若新的内存硬限制小于当前用量，先降低用量再重载。检查与写入之间用量仍可能变化，降低硬上限前应留出余量。
- 服务退出后尝试删除空目录。仍有后代进程时保留目录和限额，后续清理由下述机制处理。

## 主进程异常退出后的恢复

Linux 上默认保留存活的旧进程，阻止同一路径的服务重复启动。以下为 main.cf 默认值，修改后在下次启动 master 时读取。SIGHUP 不会执行主动终止策略。

```ini
resource_orphan_policy = refuse
resource_orphan_timeout = 10
resource_cleanup_interval = 60
```

| 策略 | 启动时发现遗留进程 |
|---|---|
| refuse | 记录告警，跳过存在旧进程的服务。其他服务继续启动 |
| terminate | 向识别到的旧进程发送 SIGTERM，超时仍存活则拒绝重复启动 |
| kill | 先执行 terminate，超时后对仍在原服务 cgroup 中的进程发送 SIGKILL，再等最多 1 秒。若仍有进程，跳过对应服务 |
| ignore | 记录告警并允许启动。旧进程不受新 master 监管，可能出现重复业务、端口冲突或新旧进程共享更新后的限额 |

两个时间参数单位均为秒，范围 0～86400。超时由所有服务共享。清理间隔为 0 时关闭定时重试，启动和正常释放时仍尝试清理。

1. 保持 master 的配置目录绝对路径、resource_cgroup_root 和各服务配置全路径稳定。启动先取得队列目录的实例锁，使用 cgroup 的实例还会锁定配置目录。仅扫描该实例下符合命名和属主权限检查的服务目录。不要手动向其中迁入无关任务。即使服务配置已删除，主动终止策略也会覆盖其遗留进程。
2. master 根据 cgroup.events 的 populated 字段判断进程是否存活。服务换组或删除限额后仍用原服务路径匹配。主动发信号需要 pidfd 支持和信号权限，发送前会复查 PID 仍在相应 cgroup 内。无法确认或终止时保留旧进程，避免重复启动。未使用 cgroup 的服务不在扫描范围内。
3. 已重新注册的服务复用原目录。对未被引用的目录，先清理服务目录，再清理空的资源组和实例目录。未清理成功的服务目录由定时器重试。清理不会杀进程，也不会自动接管旧 worker。被跳过的服务在确认旧进程退出后，可通过服务启动命令或向 master 发送 SIGHUP 恢复。

可选在服务 .cf 中设置 `master_parent_death_signal = TERM`。默认 `none` 保留原有行为。TERM 允许 worker 处理信号后退出，KILL 强制终止 worker。该选项也可以单独使用。master 在 worker 降权后、执行服务程序前设置 [PR_SET_PDEATHSIG](https://man7.org/linux/man-pages/man2/PR_SET_PDEATHSIG.2const.html)，并复查父 PID。它也适用于父进程正常退出，不会自动传递给 worker 后续 fork 的子进程。服务自身再次变更凭据或执行带有特殊权限的程序可能清除此设置。

## 资源使用统计与监控

在 master_ctl 原有的管理地址上使用以下命令。可以用 `-s /path/to/master.sock` 或 `-s host:port` 指定实例。

```sh
master_ctl resource_list
master_ctl resource_stat mail_read
master_ctl resource_stat /opt/acl-master/conf/service/imap.cf
master_ctl -a resource_stat -g mail_read
master_ctl -a resource_stat -f /opt/acl-master/conf/service/imap.cf -j
master_ctl -w 2 resource_list
```

交互模式可以输入 resource_list 或 resource_stat 后接组名或服务配置绝对路径。命令行的 `-j` 输出 JSON，`-w 秒数` 每隔指定秒数再次请求，Ctrl+C 停止。组合使用时每行一个 JSON 对象。新命令在查询失败时以非零状态退出。管理接口请求格式见[协议](protocol.md#7-资源组和服务监控)。

已有受管服务无需更改配置即可读取当前可用的内核指标。默认不会为统计额外启用控制器。若需完整统计，可以在 main.cf 添加 `resource_monitor_all = 1`，然后重载。master 会尝试在受管实例和组目录内启用父级已委派的 cpu、memory、pids 和 io 控制器，不修改系统根目录。此设置不为原先未受限的服务创建 cgroup。关闭选项后停止主动启用，不强制关闭已启用的控制器。

**读取结果**

- active 表示已绑定且目录可用。inactive 表示资源组当前没有已注册服务。unmanaged 表示服务没有独立 cgroup，例如只设 CPU 亲和性或 OOM 评分。unavailable 表示对应目录不可访问。未绑定时只返回身份、状态和进程等元数据。
- 限制值 `max` 表示本层未限制，仍需遵守祖先额度。JSON 中 null 或缺失的指标、表格中的短横线表示没有可用数据。组值直接读取父 cgroup，可能包含正在退出的进程，不能再与子服务相加。proc_total 只统计 master 管理的直接 worker，tasks_current 还包括线程和派生进程。
- CPU 每约 1 秒在事件循环中采样一次，首次采样尚无速率。各客户端共用同一个采样窗口。cpu_usage_percent 以一个逻辑 CPU 为 100%，短采样窗口可能略超配额。cpu_throttled_percent 是窗口内发生限流的周期数占比，无周期增量时为 null。sample_usec 给出实际窗口长度。其余指标在请求时读取，跨文件读取并非原子快照。
- 计数器累计至对应 cgroup 被删除。worker 重启时，复用的服务目录保留累计值，独立 worker 目录重新计数。服务换组后新查询指向新绑定。此功能提供当前状态与内核累计值，不持久化历史序列。

| 指标 | 说明 |
|---|---|
| cpu_limit_percent、cpu_period_us、cpu_burst_us、cpu_weight | 本层 CPU 上限、周期和突发微秒数、调度权重 |
| cpu_usage_usec、cpu_user_usec、cpu_system_usec | CPU 累计总时间、用户态及内核态时间，单位微秒 |
| cpu_periods、cpu_throttled_count、cpu_throttled_usec | 调度周期数、累计限流次数和限流微秒数 |
| memory_current、memory_max、memory_peak、memory_high | 当前用量、硬上限、峰值及回收阈值，API 单位字节，表格为 MiB |
| memory_usage_percent | 当前用量占本层有限硬上限的百分比 |
| memory_swap_current、memory_swap_max | Swap 用量和限额，单位字节 |
| memory_high_events、memory_max_events | 内核 memory.events 中的 high、max 次数 |
| oom、oom_kill、oom_group_kill | memory.events 中的 OOM、被杀、整组终止计数，默认包含后代 |
| local_oom、local_oom_kill、local_oom_group_kill | memory.events.local 本层事件，可区分触发限额的组与被杀进程所在的服务 |
| oom_score_adj | 服务配置的调整值，未配置为 null，实际继承值可从 /proc/PID/oom_score_adj 核对 |
| tasks_current、tasks_max、tasks_max_events | 当前任务数、上限、触顶计数。各层直接读取 pids.events，部分内核会在发起 fork 的叶节点记录祖先限额造成的拒绝 |
| io_read_bytes、io_write_bytes、io_read_ops、io_write_ops | io.stat 各设备的读写字节数及操作次数之和 |
| {cpu,memory,io}_pressure_{some,full}_{avg10,avg60,avg300,total_usec} | 内核 PSI 的 10、60、300 秒压力百分比及累计微秒数，按内核可用性返回 |

## 资源超限告警与 OOM 主动通知

默认关闭，无需改动旧配置、管理客户端或 HTTP 请求。告警在 master 的采样定时器中判断，无需运行 master_ctl。组与服务分别配置，不互相继承。以下示例追加到前面已经配置三项限额的 mail.cf 和 imap.cf 中。

资源组文件 mail.cf

```ini
resource_alert_cpu_percent = 80
resource_alert_memory_percent = 85
resource_alert_tasks_percent = 90
resource_alert_oom = yes
resource_alert_notify_addr = /run/acl-master/resource-alert.sock
resource_alert_notify_recipients = ops@example.com
```

服务文件 imap.cf

```ini
master_alert_cpu_percent = 90
master_alert_memory_percent = 80
master_alert_tasks_percent = 90
master_alert_oom = yes
master_alert_notify_addr = /run/acl-master/resource-alert.sock
master_alert_notify_recipients = mail@example.com
```

- 三项阈值取整数 1～100，省略或写 0 关闭。要求同层分别存在 cpu_percent、memory_max、tasks_max，缺少对应限额时配置无效。CPU 按使用量占本层配额的比例计算，例如额度 200、阈值 80 表示达到 1.6 个逻辑 CPU。内存和任务数按当前值除以本层硬上限计算。任务数包括线程。
- 每约 1 秒采样，连续两次达到或超过阈值发送 high，持续超限期间不重复。连续两次低于阈值发送 recovered。读取失败打断连续判定，不会触发恢复。重载修改某项阈值时重新判定该项，关闭不发送恢复。
- alert_oom 取 yes 或 no，默认 no。可单独启用，此时也需要可用的 memory 控制器，会为服务创建受管 cgroup。首次绑定时记录已有计数，此后每个采样窗口合并发送一次有增量的通知。不会仅凭进程收到 SIGKILL 推断 OOM。重启 master 不补发离线期间事件。
- 多层都开启时，同一次 OOM 可能收到多条消息。组和服务读取 memory.events，通常包含后代。oom_delta 是 OOM 次数，oom_kill_delta 是被杀计数，oom_group_kill_delta 是整组终止计数。local_oom_delta 只统计本层触发，父级缺少 memory.events.local 时为 -1。各文件读取存在时间差，必要时用 resource_stat 交叉核对。
- 始终写 master 日志。设置 alert_notify_addr 后通过现有异步线程池向独立接收端发送，支持 Unix 流套接字路径或 host:port。推荐使用权限受限的 Unix 套接字。alert_notify_recipients 仅传递收件人，缺省沿用 admin@root.domain，由接收端负责邮件等转发。发送失败或线程池排队达到 256 时记录日志，不进行持久化重试。
- 旧 master_notify_addr 及 master_notify_recipients 继续用于退出通知。不要把资源告警发给旧 master_monitor 的 monitor.sock，旧程序会将消息统一归类为 service_dead。

每条通知通过单独连接发送一行 URL 编码的表单数据，以 CRLF 结束，无需应答。字段沿用 path、conf、ver、pid、rcpt、info。pid 为 0，表示 cgroup 事件。组的 path 为 acl_master，服务为可执行文件路径，conf 为对应组或服务的配置路径。接收端按字段名解析，不依赖到达顺序。解码后的 info 示例见下方，未分组时 group 为空。

```text
resource scope=service group=mail_read event=high metric=memory usage_percent=82.10 threshold_percent=80
resource scope=service group=mail_read event=recovered metric=memory usage_percent=64.20 threshold_percent=80
resource scope=group group=mail_read event=oom oom_delta=1 oom_kill_delta=1 oom_group_kill_delta=0 local_oom_delta=1
```

## master_monitor 接收与事件管理

先升级 master_monitor，再将组和服务的 alert_notify_addr 指向它监听的 Unix 流套接字或 TCP 地址，例如 /opt/soft/acl-master/var/public/monitor.sock。该地址可与进程死亡通知共用。无需改变已有通知接收端。

新版 master_monitor 按 pid 为 0 且 info 以 resource 开头的约定识别资源告警，在自身日志记录 resource_alert，原有进程死亡消息继续上报给 guard_manager。可选地在 master_monitor.cf 的服务块内指定独立的转发地址。

```ini
resource_guard_manager = 127.0.0.1:8391
```

此地址需要支持 guard_report 传输的 JSON，短消息使用 UDP，长度达到 1460 字节时使用 TCP IPC。消息字段为 cmd（resource_alert）、timestamp（接收时间）、kind、group、event、conf、path、rcpt 和 info。未配置时只在接收端记录日志。不要将此项指向只识别 service_dead 的旧 service_guard。

### 查询当前告警与历史

```sh
master_ctl resource_alerts
master_ctl -w 2 resource_alerts mail_read
master_ctl resource_history
master_ctl resource_history /opt/acl-master/conf/service/imap.cf
master_ctl -j -a resource_history -g mail_read
master_ctl -j -a resource_alerts -f /opt/acl-master/conf/service/imap.cf
```

交互模式也支持两个新命令。按组查询包括组本身、全部后代组以及相应服务。按路径查询匹配服务及其 worker。当前告警只包含已确认且尚未恢复的阈值超限，时间是告警开始时间。恢复后从当前列表移除。关闭策略或释放绑定时清除当前状态，不合成恢复事件。OOM 是瞬时事件，只进入历史。接口示例见[管理协议](protocol.md#8-资源告警和历史事件)。

### 保存与恢复

acl_master 在通知投递前直接记录 high、recovered 和 oom，不依赖 master_monitor 在线。进程退出通知继续走原有通道，不计入资源历史。

main.cf 中可以设置以下参数。下面是默认值，原有配置无需修改。

```ini
resource_history_limit = 256
resource_history_ttl = 0
```

- resource_history_limit 为整个实例可查询的历史条数，取整数 1～10000。先按写入顺序取最近的有效记录，再按组名或服务路径筛选。
- resource_history_ttl 为保存期限。0 表示不限时间，正整数按秒计算，也可加小写 s、m、h、d 后缀。例如 7d 表示 7 天。换算后不超过 2147483647 秒。事件年龄达到期限即从查询结果中排除，当前仍活动的告警不受影响。
- 两项同时生效。例如设置 2000 和 7d，最多查询最近 7 天的 2000 条事件。支持 SIGHUP 热更新。任一参数非法时记录警告，整套保留策略沿用上一次有效值，首次启动使用默认值。
- 每个实例沿用 queue_directory 下的 resource-alerts.jsonl 和上一代 .1，按需创建，权限 0600。每代最多保存配置的条数，轮转期间两个文件合计最多两倍条数。启动和重载时按窗口裁剪两代文件，缩小窗口可能永久删除较早记录。启用期限后，后台每隔保存期限与 60 秒中较短的时间检查过期数据，即使没有新告警也会清理。清理使用同目录临时文件和原子替换。
- 重启后从磁盘恢复历史，当前状态由新采样重新确认。文件写入失败时保留内存记录并记警告。后续写入时会尝试重写该代记录，不保证补写成功。不逐条执行 fsync，系统断电可能丢失最近写入。请使用可靠的本地可写队列目录。

## Prometheus 指标

在 main.cf 中启用只读抓取路径。支持重载，默认 resource_prometheus 为 0，不新增端口，不需要配置告警。

```ini
resource_prometheus = 1
# 可选，尝试启用已委派的控制器以获得更完整的指标
# resource_monitor_all = 1
```

与管理 API 复用 manage_addr。管理接口还提供服务控制命令，指标也包含服务配置路径。请保持原有访问限制。若需远程抓取，建议只代理 GET /metrics 并拒绝携带管理命令的请求，不向外部开放整个管理地址。使用 Unix 套接字时可直接检查。

```sh
curl --unix-socket /opt/soft/acl-master/var/public/master.sock http://localhost/metrics
```

若管理地址已监听本机 127.0.0.1:8399，同机 Prometheus 可在 prometheus.yml 添加以下抓取配置。仅修改 resource_prometheus 不会更改监听地址。

```yaml
scrape_configs:
  - job_name: acl_master
    metrics_path: /metrics
    scrape_interval: 15s
    static_configs:
      - targets: ['127.0.0.1:8399']
```

嵌套组及其服务额外带 group_path 标签。原有顶层组及直属服务的既有序列不增加路径标签。新增 `acl_master_resource_group_depth{group="imap_pool",parent_group="read",group_path="mail/read/imap_pool"} 3` 表示组深度，顶层组的 parent_group 为空。按组名查询父组本身即可获得子树用量。以下分别查询 mail 的直接子组和 mail 子树下嵌套组中的服务内存。

```promql
acl_master_resource_group_depth{parent_group="mail"}
acl_master_resource_memory_usage_bytes{kind="service",group_path=~"mail/.+"}
```

所有指标以 acl_master_resource_ 开头。标签 kind 为 group、service 或 worker，仅 worker 带 pid。进程频繁更换时会产生较多时间序列，统计服务总量时请筛选 kind="service"。group 为组名，conf 为服务配置全路径。组的 conf 和独立服务的 group 为空，Prometheus 可能省略空标签。组值直接来自父 cgroup，统计总量时不要把父子两级相加。未启用控制器、尚未形成采样窗口或上限为 max 时省略相应数值。没有独立 cgroup 的服务仍可见身份和 worker 数。

| 指标后缀 | 含义 |
|---|---|
| info、workers、services、direct_services、active_alerts | 身份信息（附 state 标签）、worker 数、子树服务数、直属服务数、本层活动阈值告警数 |
| cpu_usage_cores、cpu_limit_cores、cpu_throttled_ratio | 最近采样窗口使用的核数、本层有限配额、限流周期占比 |
| cpu_usage_seconds_total、cpu_user_seconds_total、cpu_system_seconds_total | CPU 累计时间，单位秒 |
| cpu_periods_total、cpu_throttled_periods_total、cpu_throttled_seconds_total | 调度周期、限流周期、限流秒数 |
| memory_usage_bytes、memory_limit_bytes、memory_high_bytes、memory_peak_bytes、memory_usage_ratio | 内存当前值、上限、回收阈值、峰值、占本层上限的比例 |
| swap_usage_bytes、swap_limit_bytes | Swap 当前使用量及上限 |
| memory_high_events_total、memory_limit_events_total | 内存 high 与 max 事件 |
| oom_events_total、oom_kills_total、oom_group_kills_total | memory.events 计数，带 local_ 前缀的对应指标只统计本层 |
| tasks、tasks_limit、tasks_limit_events_total | 任务数、上限及触顶次数 |
| io_read_bytes_total、io_written_bytes_total、io_reads_total、io_writes_total | 块设备读写字节和操作计数 |
| pressure_stall_seconds_total | 累计 PSI 停顿秒数，resource 为 cpu、memory 或 io，mode 为 some 或 full |

以 _total 结尾的指标为 counter，随 cgroup 重建可能重置。其余为 gauge。抓取复用资源统计快照，不改变 CPU 采样窗口。示例 PromQL 分别查询服务内存使用百分比、组 CPU 使用核数和最近五分钟各服务被 OOM 杀掉的次数。

```promql
100 * acl_master_resource_memory_usage_ratio{kind="service"}
100 * acl_master_resource_memory_usage_ratio{kind="worker",pid="1234"}
rate(acl_master_resource_cpu_usage_seconds_total{kind="group"}[5m])
increase(acl_master_resource_local_oom_kills_total{kind="service"}[5m])
```

## 集成测试

在独立 Linux 测试环境中构建 acl_master，确保可写 cgroup v2，已启用 cpu、memory、pids 且支持 cpu.max.burst 和 memory.swap.max。在仓库根目录运行：

```sh
sudo python3 app/master/tests/resource_limits.py app/master/daemon/acl_master
sudo python3 -B app/master/tests/resource_stats.py app/master/daemon/acl_master app/master/tools/master_ctl/master_ctl
```

测试使用临时配置、独立 master 和短时 CPU 负载，检查同名配置文件、多 worker、共享额度、实际 CPU 限流、异常拉起、错误配置保护、换组、解除限制及退出清理。

### 多级资源组测试

仅在隔离 Linux 虚拟机中运行。包含 CPU 并发限流、真实 OOM、热重挂、非法拓扑、历史归属、强制结束测试 master 和递归清理。提供最后三个可选参数时还会检查指标格式、实际 PromQL 查询和 master_monitor 转发。

```sh
sudo python3 -B app/master/tests/resource_nested.py app/master/daemon/acl_master app/master/tools/master_ctl/master_ctl /usr/bin/promtool /usr/bin/prometheus app/master/tools/master_monitor/master_monitor
```

### kill -9 恢复测试

在具备 pidfd 支持的隔离 Linux 测试虚拟机运行。脚本只对自己启动的临时 master 执行 SIGKILL，保留第二个实例作为对照。检查四种恢复策略、拒绝重复启动、父进程死亡信号、降权、空目录复用和定时回收。

```sh
sudo python3 -B app/master/tests/resource_recovery.py app/master/daemon/acl_master
```

### 告警与通知测试

仅在隔离虚拟机中运行，会触发真实 OOM。测试自建临时 Unix 流套接字接收通知，核对两级 CPU、内存和任务数的超限、去重、恢复、OOM 增量和收件人，检查 worker 重启、普通 SIGKILL 和热关闭告警。

```sh
sudo python3 -B app/master/tests/resource_alerts.py app/master/daemon/acl_master
```

### 接收与事件查询测试

在隔离的 Linux 虚拟机中启动真实 master_monitor 与两个独立的本地接收端，验证资源告警、进程死亡分流、命令行和管理接口、历史恢复及日志轮转。会实际触发受限服务 OOM。Linux aarch64 下如默认 lib_fiber 构建缺少 SETJMP/LONGJMP，可在构建 C 协程库时使用 `make -B -C lib_fiber/c static JMP_CTX=USE_JMP_SYS`。

```sh
sudo python3 -B app/master/tests/resource_events.py app/master/daemon/acl_master app/master/tools/master_ctl/master_ctl app/master/tools/master_monitor/master_monitor
```

### 历史保留和 Prometheus 联调

仅在隔离虚拟机内运行。测试真实触发两次 OOM，检查数量与期限、轮转、重载、后台清理和指标。提供最后两个参数时还会用 promtool 校验文本并临时启动本地 Prometheus，检查抓取和 PromQL 查询。

```sh
sudo python3 -B app/master/tests/resource_metrics.py app/master/daemon/acl_master /usr/bin/prometheus /usr/bin/promtool
```

### 真实 OOM 压力测试

仅在隔离的 Linux 测试虚拟机内执行。测试会实际触发内核 OOM，使用临时服务和配置，要求支持 memory.events.local。每轮最多申请 80 MiB 压力内存，并逐页写入。每个场景连续运行两轮，第二轮使用自动拉起后的进程。

```sh
sudo python3 -B app/master/tests/resource_oom.py app/master/daemon/acl_master
```

| 场景 | 限额与负载 | 需要核对的现象 |
|---|---|---|
| service | 服务 32 MiB，组 128 MiB | 服务级触发 OOM，同组其他服务正常响应 |
| group | 组 64 MiB，压力服务占用较多 | 组级触发 OOM，压力 worker 被杀 |
| whole-group | 组 64 MiB，resource_memory_oom_group = yes | 同组两个服务的 worker 均被杀并重启 |
| heavy-peer | 组 64 MiB，同组另一服务预先占用 36 MiB，压力服务再申请 26 MiB | 观察内核选择同组占用较大的另一服务 |
| protected-peer | 与 heavy-peer 的负载相同，压力服务 +500，另一服务 -500 | 检查内核改选压力 worker，重启后重新读取两个进程的评分 |

测试在每轮中查询主进程管理接口、探测对照服务的 Unix socket，检查重启后的 PID、cgroup 归属和 memory.max。memory.events.local 的 oom 用于判断触发层级，oom_kill 用于定位被杀进程所属服务。部分内核整组杀进程时会重复统计首个 PID，应与主进程日志和 PID 变化交叉核对。

默认组级 OOM 的受害者由内核选择，具体结果可能受内核版本、进程内存占用和 OOM 评分影响。即使不开启整组 OOM，发起内存分配的进程也可能幸存。需要隔离故障的关键服务宜放在不同组，并为各服务设置独立硬上限。


### 单个 worker 的 Linux 集成测试

仅在隔离的 cgroup v2 测试虚拟机内运行，会真实触发 OOM 并强制终止测试实例。以下命令从 app/master 目录执行。

```sh
sudo python3 -B tests/resource_workers.py daemon/acl_master tools/master_ctl/master_ctl tools/master_monitor/master_monitor /usr/bin/promtool /usr/bin/prometheus
```

测试覆盖两个 worker 的 CPU 竞争、分层 OOM、补拉、告警和恢复、监控转发、历史、重载、主进程异常退出后的遗留进程清理以及 PromQL 查询。

## 在线修改资源基础配置

Linux cgroup v2 节点在 resource_list 中返回 live_config=1。通过本机 Unix 管理套接字执行，服务标识须与管理接口列出的完整配置路径一致，保留原有的 ../ 路径段。组名指向已有资源组。

```sh
sock=/opt/acl/var/public/master.sock
svc=/opt/acl/conf/service/demo.cf
master_ctl -s "$sock" resource_config_check "$svc" cpu_percent=75 memory_max=256M worker_cpu_percent=30 resource_group=tools
master_ctl -s "$sock" resource_config_apply "$svc" cpu_percent=75 memory_max=256M worker_cpu_percent=30 resource_group=tools
master_ctl -s "$sock" resource_config_apply tools cpu_percent=100
master_ctl -s "$sock" resource_config_apply "$svc"
master_ctl -s "$sock" resource_audit tx:事务号
```

服务字段可省略 master_ 前缀，用 - 删除指定字段。省略所有变更项可应用已保存的资源配置。可传 revision 拒绝过期写入。支持 CPU、内存、Swap、任务数、对应使用率告警、OOM 事件开关和服务所属组。进程启动选项、CPU 亲和性、OOM 分数等仍需通过原有发布流程修改。清除最后一个 worker 默认限制时保留已有独立 cgroup 和 PID 策略。

预检查会暂存和解析候选文件，不替换正式文件或移动进程。实际应用时重新检查进程与额度，拒绝不安全的内存、Swap 或任务数降额。并发分配仍可能使内存用量在检查后变化。在线迁移不转移历史内存记账。现有策略继续按限时、临时、永久、基础配置的顺序生效。

服务配置以单文件原子替换为提交点。提交失败会尝试恢复原有额度与进程归属，若报告回滚不完整，请检查实际 cgroup 与审计。异常退出后启动时从已提交文件和持久化策略重新构建。审计中的 102 仅表示已登记，超时或没有最终结果时应核对文件和运行状态。Web 另存历史版本。

在隔离测试机的 app/master 下执行以下命令可额外模拟文件替换失败。

```sh
sudo unshare -m --propagation private env ACL_TEST_PRIVATE_MOUNT=1 python3 -B tests/resource_config.py daemon/acl_master tools/master_ctl/master_ctl tools/master_web/master_web
```

## 在线资源组管理和服务迁移

支持 Linux cgroup v2。沿用 resource_group_directory 和本机 Unix 管理套接字。
组目录、服务配置目录及相关文件应属 acl_master 运行账号，其他用户和组不可写。
目录使用真实绝对路径。首次升级需启动新版程序，此后的在线操作无需重载或重启服务。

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

- 组及归属变更直接保存为原有格式。空组按需创建内核目录。已有组通过 resource_group_move 单独修改父组。
  删除前须先清理服务配置引用、子组和额度覆盖。原有 resource_set 和 resource_reset
  仍负责临时、永久及限时额度覆盖，优先级高于组文件的基础额度。
- 预检查会短暂建立候选 cgroup，验证各层控制器和额度，保守估计新增线程及驻留内存。
  预检查结束后清理候选目录。实际迁移时会重新检查。服务通过配置全路径标识，
  不能传入自选 PID。请在 worker 稳定时迁移；若有未跟踪的派生进程，请先处理。
- 迁移按 worker 逐个执行，无法保证多个 PID 在同一瞬间切换。旧内存仍按 Linux
  内核原有归属记账，不能通过迁移立刻改变历史内存归属。共享内存可能使 RSS 预估偏高。
  迁移后的监控按目标组重新采样。移出资源组后，运行中的服务仍使用独立服务目录。
- 配置先写到同目录临时文件，进程迁移及核实成功后原子替换。失败时尝试迁回已移动的进程。
  若返回 incomplete rollback，应逐个核对 /proc/PID/cgroup 和磁盘配置。
  主进程异常退出后以最后提交的配置恢复，遗留进程由 resource_orphan_policy 处理。
  默认 refuse 会阻止重复启动仍有遗留进程的服务。状态 102 表示开始处理，若只有
  102 或连接中断，应先核实磁盘内容及运行状态再决定是否重试。

隔离 Linux 测试命令如下。

```sh
sudo python3 -B app/master/tests/resource_online.py app/master/daemon/acl_master app/master/tools/master_ctl/master_ctl
```
使用相同的 Linux Makefile 编译产物验证提交失败时的回退。测试单独链接临时程序，
仅让测试服务配置的最终 rename 返回 ENOSPC，不修改正常二进制。

```sh
sudo python3 -B app/master/tests/resource_online_rollback.py app/master/daemon "$PWD"
```

## 迁移整棵资源组与批量服务

```sh
master_ctl -s "$sock" resource_group_move read parent=storage check=1
master_ctl -s "$sock" resource_group_move read parent=storage
master_ctl -s "$sock" resource_group_move read parent=-
master_ctl -s "$sock" resource_service_batch read /opt/acl/conf/a.cf /opt/acl/conf/b.cf check=1
master_ctl -s "$sock" resource_service_batch read /opt/acl/conf/a.cf /opt/acl/conf/b.cf
master_ctl -s "$sock" resource_audit tx:1798427456-1492546-4
```

新父组必须存在，不能选自身及后代，所有后代调整后仍须在 16 层内。
整组迁移仅改组根文件的 resource_parent，运行中的各服务和 worker 保留原额度覆盖。
批量迁移仅修改目标服务的 master_resource_group。单次批量最多 32 个服务，
整组最多 256 个服务，受影响服务的路径及归属摘要上限 8192 字节。
主进程同步处理请求，迁移逐个 PID 执行。建议在业务低峰先带 check=1 检查累计额度。
预检查和执行各自独立，执行时重新评估。历史内存归属仍受 cgroup v2 限制。

每次提交前会在主配置目录持久化 .resource-move 日志，并在各配置所在目录保存临时副本。
主配置目录和相关文件须归运行账号所有，其他账号及组不可写。提交失败将尝试恢复旧文件并迁回进程。
若主进程异常退出，重启时先按原有孤儿策略处理遗留进程，加载服务前检查日志并回退未提交的配置。
若文件已被其他程序替换且无法确认身份，恢复会停止，请保留日志及相关 .acl-online- 文件进行核查。
审计与配置独立持久化，若提交后未写入最终审计，需用 resource_stat 和配置文件核对。

```sh
sudo python3 -B app/master/tests/resource_batch.py app/master/daemon/acl_master app/master/tools/master_ctl/master_ctl
```
