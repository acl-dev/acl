# acl_master 子进程资源管理设计与使用指南

**简体中文** | [English](resource_management_EN.md)

本文面向部署服务的管理员和维护 acl_master 的开发者。示例使用 Linux cgroup v2 和标准安装目录 `/opt/soft/acl-master`。所有额度都是示例值，应用到已有服务前，请先查看业务峰值、线程数和当前内存用量。

- 初次使用可先看[环境检查](#环境检查)和[通过网页配置](#通过网页配置)。
- 需要在部署时统一配置，可看[文件配置示例](#文件配置示例)。
- 需要在线变更或自动化运维，可看[命令行操作](#命令行操作)和[管理接口](#管理接口)。
- 遇到配置与运行值不一致，可看[验证与排查](#验证与排查)。

## 设计目标与资源层级

acl_master 用**服务配置文件的完整路径**标识服务。两个配置文件即使启动同一个可执行程序，也能拥有不同的额度。将它们加入同一个资源组，就可以再给这批服务设置共享上限。服务重启后 PID 会变，服务标识保持不变。

下面以邮件业务为例。顶层组 `mail` 覆盖整个业务，子组 `read` 负责读取请求，`imap.cf` 和 `search.cf` 是已有服务。图中的文件名省略了目录，实际操作使用完整路径。

```text
acl_master 实例对应的 cgroup 子树                     CPU       内存上限
└── mail                                            300%       2 GiB
    ├── read                                        200%       1 GiB
    │   ├── imap.cf                                 120%     512 MiB
    │   │   ├── Worker A                             80%     320 MiB
    │   │   └── Worker B                             80%     320 MiB
    │   └── search.cf                               100%     640 MiB
    └── smtp.cf                                     150%       1 GiB
```

**同一进程同时受本层和所有祖先层限制。** 上限按层共享，不会预留或平均分配。

- `100%` 对应一个逻辑 CPU。两个 IMAP Worker 同时繁忙时，各自最多用到 80%，合计最多 120%。若 A 平均使用 80%，同一统计周期内 B 可用的服务额度约为 40%。
- 两个 Worker 的内存上限之和为 640 MiB，但它们合计受服务的 512 MiB 限制。若 IMAP 已占用 500 MiB，`read` 组在 1 GiB 上限内只剩约 524 MiB 余量可供其他分配使用。
- `read` 和 `smtp.cf` 的 CPU 上限之和为 350%，上级 `mail` 仍只允许合计使用 300%。父组的统计已包含后代，汇总时不可重复相加。

一个服务最多有一个直属组，也可以不加入组、仅设置服务或 Worker 限额。一个组最多有一个父组，最多嵌套 16 层。没有配置资源限制的旧服务可以继续运行。

## 从配置到内核

| 阶段 | acl_master 的处理 |
| --- | --- |
| 读取配置 | 读取主配置、组定义和服务配置，解析父子关系，检查组名、循环引用、额度及阈值。 |
| 准备资源 | 按实例配置目录和服务配置路径生成各自的目录标识，按需创建组和服务 cgroup，启用所需控制器，合并配置与额度策略。 |
| 启动进程 | 主进程先准备 Worker 目录，子进程在降权和执行服务程序前加入目标 cgroup。要求的限制无法应用时，本次启动失败，避免进程在无限额状态下运行。 |
| 运行与采样 | 内核执行限额。acl_master 采样各层的使用量和事件计数，提供查询、告警及 Prometheus 导出。 |
| 退出与重建 | 进程退出后释放绑定并尝试删除空目录。若服务按原有进程管理策略补拉，新 Worker 重新加入对应层级并应用当前额度。 |

acl_master 主进程留在业务子树之外。组目录用于汇总，下级服务使用独立目录。默认多个 Worker 共享服务目录。配置独立 Worker 额度或 Worker OOM 监控后，每个 Worker 使用单独的子目录，其线程及通常继承该目录的派生进程共享这份额度。

```text
<resource_cgroup_root>/acl-master-<实例标识>/
└── group-mail/
    ├── group-read/
    │   ├── service-<imap 配置路径标识>/
    │   │   ├── worker-<标识>/
    │   │   └── worker-<标识>/
    │   └── service-<search 配置路径标识>/
    └── service-<smtp 配置路径标识>/
```

不要根据 PID 拼接目录名。实际路径可从「资源详情」、`resource_stat` 的 `cgroup` 字段或 `/proc/<PID>/cgroup` 获取。

## 环境检查

### 1. 核对实例和控制器

在目标 Linux 节点执行下列只读命令。多实例共存时，先确认安装目录和管理套接字属于目标实例。若指定了其他 `resource_cgroup_root`，请替换下方路径。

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

文件系统类型应为 `cgroup2fs`。CPU、内存、任务数分别依赖 `cpu`、`memory`、`pids`。所需控制器应已向下委派，运行 acl_master 的账号需要有创建子目录、写入控制文件和迁移进程的权限。容器或 systemd 环境请检查上级委派和挂载权限，避免直接修改其他实例的控制组。

### 2. 核对主配置

主配置位于 `/opt/soft/acl-master/conf/main.cf`。以下只列相关字段，已有同名项请原位修改。

```ini
service_directory = /opt/soft/acl-master/conf/service
resource_group_directory = /opt/soft/acl-master/conf/resource
manage_addr = /opt/soft/acl-master/var/public/master.sock
resource_prometheus = 1

# 可选项，以下为默认值
#resource_cgroup_root = /sys/fs/cgroup
#resource_monitor_all = 0
#resource_history_limit = 256
#resource_history_ttl = 0
#resource_orphan_policy = refuse
#resource_orphan_timeout = 10
#resource_cleanup_interval = 60
```

- 自 3.5.5-11 起，DEB、RPM 和 macOS 包全新安装时默认开启指标导出。升级保留原有主配置，源码默认关闭。Linux cgroup v2 限额功能与指标导出开关相互独立。
- 组目录与服务扫描目录必须分开。组目录仅扫描顶层的普通 `.cf` 和 `.conf` 文件，不跟随文件符号链接。资源组层级由配置表达，无需嵌套文件夹。
- Web 需要管理组文件时，检查 `conf/master_web.access.deploy` 中的 `groups local /opt/soft/acl-master/conf/resource` 是否与主配置一致。自定义节点请使用对应的节点名。已加载服务按配置路径自动发现。
- 手工更改主配置或组文件后，按实例重载。标准安装可执行 `sudo sh /opt/soft/acl-master/sh/master.sh reload`。它也会读取其他待生效的配置，可能更换 Worker。仅调整在线支持的额度或所属组时，优先使用下面的在线操作。

## 通过网页配置

1. 登录 master_web，选择目标节点。在「主配置」核对配置目录和管理地址，在「资源监控」查看已有服务和基线用量。
2. 进入「资源组管理」，先创建顶层组 `mail`，再创建子组 `read`，选择 `mail` 为父组。按层级图填写额度。空组在首次绑定服务前可显示为空闲。
3. 在「服务管理」或「资源监控」找到 IMAP 服务，核对完整配置路径，打开「资源设置」。选择 `read`，填写服务总额度和单个 Worker 额度。再将搜索服务加入 `read`，将 SMTP 服务加入 `mail`。
4. 支持在线配置的本机节点默认使用「保存并立即生效」。确认差异和预检查结果后提交。若选择「仅保存」，稍后可从「待生效」项点击「立即生效」。需要审批或自定义发布流程的服务仍按原有权限发布。
5. 展开「资源监控」树，查看「资源详情」中的配置值、本层运行上限、层级有效上限。若想临时改变某个目标的额度，使用「在线调额」，并到「额度策略」查看覆盖层和到期时间。

网页操作、手工编辑、命令行是三种入口。以下示例可独立参考，已创建的组无需重复创建。

## 文件配置示例

### 定义资源组

在 `conf/resource/mail.cf` 中定义顶层组。

```ini
resource_group = mail
resource_cpu_percent = 300
resource_memory_max = 2G
resource_alert_memory_percent = 85
resource_alert_oom = yes
resource_alert_notify_addr = /opt/soft/acl-master/var/public/monitor.sock
```

在 `conf/resource/read.cf` 中定义子组。

```ini
resource_group = read
resource_parent = mail
resource_cpu_percent = 200
resource_memory_max = 1G
resource_tasks_max = 512
```

组名在实例内全局唯一，区分大小写，长度为 1～128 个字符，允许英文字母、数字、下划线、连字符和点，不能以点开头。建议文件名与组名一致。缺失父组、同名组、循环引用和超深分支都会导致校验失败。

### 将服务加入资源组

以下片段都写在**已有服务配置的服务块内**。保留原有的启动命令、监听地址、用户和进程数。资源设置不会自动将服务的 Worker 数量改为两个。

`conf/service/imap.cf` 中同时限制所有 Worker 的总用量和每个 Worker 的用量。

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

`conf/service/search.cf` 与 IMAP 共享读取组的总额度。

```ini
master_resource_group = read
master_cpu_percent = 100
master_memory_max = 640M
```

`conf/service/smtp.cf` 直接加入顶层组。

```ini
master_resource_group = mail
master_cpu_percent = 150
master_memory_max = 1G
```

初次部署可在启动前准备这些文件。若直接修改了运行实例的组定义，应先让主进程重新加载组定义。仅保存已加载服务的可在线资源字段时，也可以使用下文的 `resource_config_apply`。普通重载与在线变更走不同流程，运行中首次拆分 Worker 目录建议使用在线配置接口。

### 参数速查

同一个后缀加不同前缀即可指定作用层级。比如 `resource_memory_max` 限制整个组，`master_memory_max` 限制服务，`master_worker_memory_max` 限制每个 Worker。

| 后缀 | 内核文件 | 使用说明 |
| --- | --- | --- |
| `cpu_percent` | `cpu.max` | 正数，可保留两位小数。默认周期 100000 微秒，120% 对应 `120000 100000`。 |
| `cpu_period_us`、`cpu_burst_us` | `cpu.max`、`cpu.max.burst` | 周期为 1000～1000000 微秒。突发配额依赖内核支持。两者均需同层 CPU 上限。 |
| `cpu_weight` | `cpu.weight` | 1～10000，同级竞争时的相对权重。单独设置权重不会封顶。 |
| `memory_high` | `memory.high` | 触发回收和限速，不得高于同层硬上限。 |
| `memory_max` | `memory.max` | 硬上限。无法回收足够内存时可能触发 OOM。 |
| `memory_swap_max` | `memory.swap.max` | 单独约束 Swap，0 表示禁止使用。 |
| `memory_low`、`memory_min` | `memory.low`、`memory.min` | 内存回收保护，实际保护量受祖先设置影响。 |
| `memory_oom_group` | `memory.oom.group` | 默认 `no`。设为 `yes` 可能使同一子树的多个进程一起被终止。 |
| `tasks_max` | `pids.max` | 限制进程和线程总数。控制 Worker 数量请用原有的 `master_maxproc`。 |

容量可写字节整数或 `K`、`M`、`G` 等后缀，按 1024 进制换算。取消配置时通常删除对应字段，不能统一用 0 表示不限。

默认 `master_resource_scope = service`。旧配置若使用 `process`，原来的 `master_` 额度作用于每个 Worker，至少需要一个限额，不能与 `master_worker_` 额度混用。要同时限制服务和 Worker，请使用默认作用域及上面的两套字段。

如果需要限制进程可运行的 CPU 集合，可在服务中设置 `master_cpu_affinity = 0,2-4`，编号必须属于主进程可使用的 CPU 集合。亲和性决定进程能在哪些 CPU 上运行，`cpu_percent` 决定可使用多少 CPU 时间。只设置亲和性不会创建独立 cgroup。

## 命令行操作

以下示例假设目标服务已由该实例加载。先执行一次变量定义。若服务清单中路径包含 `bin/../conf/` 等片段，应按清单原样传入，避免用文件名、进程名或自行规范化的路径替代。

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

`resource_stat read` 包括该组、后代组、服务及独立 Worker。按服务路径查询可查看该服务及其独立 Worker。按 PID 查询请使用 `resource_stat pid:1234`，把 1234 换成当前独立 Worker 的实际 PID。

### 修改基础配置并立即生效

已经配置好 `read` 组时，可以把 IMAP 服务加入该组，并在同一次操作中调整服务总额和 Worker 默认值。

```sh
master_resource_ctl resource_config_check "$imap" \
    resource_group=read cpu_percent=140 memory_max=640M \
    worker_cpu_percent=90 worker_memory_max=384M
```

先检查返回状态。预检查会解析候选配置、检查进程清单和容量，可能暂时创建候选目录，不会迁移进程或替换正式配置。确认后再提交。

```sh
master_resource_ctl resource_config_apply "$imap" \
    resource_group=read cpu_percent=140 memory_max=640M \
    worker_cpu_percent=90 worker_memory_max=384M
master_resource_ctl resource_stat "$imap"
master_resource_ctl resource_audit "$imap"
```

- 服务参数可省略 `master_` 前缀，`worker_` 前缀必须保留。删除单个服务配置项时将值写成 `-`，例如 `worker_cpu_percent=-`。若同层还配置了对应的 CPU 告警阈值，需一起清除。
- 已通过文本编辑器保存资源参数时，执行 `master_resource_ctl resource_config_apply "$imap"` 可应用保存的资源字段。该命令不发布业务参数、CPU 亲和性或 OOM 分数等进程启动设置。
- 在线更新基础额度会同时影响现有和后续 Worker。已存在的额度策略继续生效。清除最后一个 Worker 默认限制后，已建立的 Worker 目录可以继续保留，避免丢失当前 PID 的独立策略。
- 单服务变更先暂存配置，执行时重新检查并应用内核变更，最后原子替换配置文件。提交失败会尝试恢复原额度和归属。若提示回滚不完整，应核对实际 cgroup 和磁盘文件。Web 还会保留配置版本备份。

### 临时、限时和永久调额

如果只想应对短时高峰，可以用 `resource_set` 覆盖基础值。它不改写服务或组的配置文件。以下命令以已绑定、没有其他覆盖的服务为例。

```sh
master_resource_ctl resource_set "$imap" cpu_percent=160 \
    mode=timed ttl=1800 reason=peak
master_resource_ctl resource_overrides "$imap"
master_resource_ctl resource_stat "$imap"
```

此时服务 CPU 上限为 160%，仍受组和 Worker 上限约束。30 分钟后，若下层没有其他覆盖，服务回到当前基础配置值。若要提前结束这次调整，执行 `master_resource_ctl resource_reset "$imap" mode=timed`。

| 层次，从高到低 | 生效范围 | 生命周期 |
| --- | --- | --- |
| `timed` | 组、服务、独立 Worker | `ttl` 单位为秒。组与服务保存到期时间，停机时间也计入。 |
| `temporary` | 组、服务、独立 Worker | 默认模式，当前绑定有效。主进程重启后不恢复。 |
| `permanent` | 组、服务 | 持久化到实例的策略文件，重载或重启后重新应用。 |
| 基础配置 | 组、服务、Worker 默认值 | 来自对应配置文件，在线修改使用 `resource_config_apply`。 |

同一目标按字段合并。例如，限时只改 CPU，永久设置的内存上限仍然有效。每个目标仅有一个限时层，再次设置有效期会改变整层的截止时间。指定 PID 的策略随该 Worker 退出失效，不传给补拉的新进程。

```sh
# 以下是相互独立的操作示例，先确认目标和原有策略
master_resource_ctl resource_set read mode=permanent cpu_percent=220
master_resource_ctl resource_set pid:1234 mode=temporary cpu_percent=60
master_resource_ctl resource_reset pid:1234 mode=temporary
master_resource_ctl resource_reset read mode=permanent
```

**恢复时请明确指定模式。** `resource_reset` 省略 `mode` 会清除该目标所有覆盖，包括永久层。若到期恢复会把上限降至当前用量以下，acl_master 会保留现值并重试，可通过 `pending_restore` 识别。

### 在线创建、迁移和删除资源组

以下演练从前面的 `mail/read` 结构开始。在测试环境操作，执行下一步前先确认上一步成功。迁移会持久化所属关系，正常情况下无需重载主进程或重启 Worker。

```sh
# 新建同级组，更新额度
master_resource_ctl resource_group_create archive parent=mail cpu_percent=150
master_resource_ctl resource_group_update archive cpu_percent=200

# 单服务迁移，预检查通过后再执行
master_resource_ctl resource_migrate_check "$search" group=archive
master_resource_ctl resource_service_move "$search" group=archive
master_resource_ctl resource_stat archive

# 将 read 整棵子树移到 archive 下，然后移回 mail
master_resource_ctl resource_group_move read parent=archive check=1
master_resource_ctl resource_group_move read parent=archive
master_resource_ctl resource_stat mail
master_resource_ctl resource_group_move read parent=mail

# 两个服务一起换组，再恢复原来的所属组
master_resource_ctl resource_service_move "$search" group=read
master_resource_ctl resource_service_batch archive "$imap" "$search" check=1
master_resource_ctl resource_service_batch archive "$imap" "$search"
master_resource_ctl resource_service_batch read "$imap" "$search" check=1
master_resource_ctl resource_service_batch read "$imap" "$search"
master_resource_ctl resource_group_delete archive
```

- `parent=-` 将组提升到顶层。单服务迁移的 `group=-` 表示移出所属组，服务自身额度仍有效。删除组之前要先移走直属服务、子组，并处理相关配置引用和额度覆盖。
- 批量迁移最多 32 个服务，整组迁移最多 256 个服务。预检查与执行是两次独立请求。主进程逐个迁移并核实 PID，不能保证多个进程在同一瞬间完成切换。
- 迁移不会立即转移旧内存的记账。迁移前分配的内存可能继续计入原组，直到释放。验证目标组时，还要观察迁移后的新分配和各进程的实际 cgroup 路径。
- 批量迁移和整组迁移使用主配置目录中的 `.resource-move` 日志。进程切换或文件提交失败时会尝试回退。若只看到审计状态 102，说明操作已登记，尚不能据此认定成功。用 `master_resource_ctl resource_audit "tx:实际事务号"` 核对最终结果，超时后先查询再决定是否重试。

## 管理接口

master_ctl 与 master_web 最终通过 acl_master 管理接口操作资源。以下例子直接访问主进程的 Unix 套接字，使用与上文一致的 `sock` 变量。URL 和 JSON 的命令名必须相同。

```sh
sudo curl --unix-socket "$sock" \
    -H 'Content-Type: application/json' \
    --data '{"cmd":"resource_stat","data":{"group":"read"}}' \
    'http://localhost/?cmd=resource_stat'
```

| 用途 | 命令 | 目标或参数 |
| --- | --- | --- |
| 查看资源树和详情 | `resource_list`、`resource_stat` | 查询目标按需选用 `group`、`path`、`pid` 之一。 |
| 检查或提交基础配置 | `resource_config_check`、`resource_config_apply` | `path` 或 `group`，额度字段与目标并列。可带 `revision` 防止覆盖已变化的文件。 |
| 设置或撤销策略 | `resource_set`、`resource_reset` | 设置时额度放在 `limits` 对象中，`mode`、`ttl`、`reason` 与 `limits` 同层。 |
| 查询策略与操作 | `resource_overrides`、`resource_audit` | 可按目标筛选，审计还可按事务查询。 |
| 查询事件 | `resource_alerts`、`resource_history` | 当前超限与历史记录分别查询。 |

在线修改配置和迁移要求本机 Unix 套接字，调用进程须为 root 或与 acl_master 的有效用户相同。相关目录和文件应归运行账号所有，组和其他用户不可写。不要把整个管理接口暴露到公网。Web 的 `POST /api` 另有节点、令牌和角色校验，不能直接照搬上面的请求体。详见[管理协议](protocol.md)和 [master_web 使用说明](../tools/master_web/README.md)。

在线变更支持的字段包括 CPU、内存、Swap、任务数、三项使用率阈值、OOM 事件开关和服务归属。切换 `master_resource_scope`、变更通知地址等应走配置发布流程。降低内存、Swap 或任务上限前要留出余量，检查通过后业务仍可能继续分配资源。

## 监控、告警和 OOM

### 读懂监控数据

`cpu_usage_percent` 以单个逻辑 CPU 为 100%。若 CPU 额度为 200%，告警阈值为 80%，达到约 160% 的 CPU 用量才算超限。`cpu_throttled_percent` 反映发生节流的调度周期占比。刚启动或迁移后可能需要等待两次采样才能看到 CPU 用量。

`memory_current` 是内核对该 cgroup 的内存记账，与把所有进程 RSS 相加的结果可能不同。`tasks_current` 包含线程。`max` 表示本层没有该项硬上限，祖先仍可能有限制。空值表示没有可用读数，不应当作零。

### 告警与通知

组、服务和独立 Worker 可分别配置 `alert_cpu_percent`、`alert_memory_percent`、`alert_tasks_percent` 和 `alert_oom`，前缀见参数表。阈值为 1～100，0 关闭。百分比阈值必须有同层对应的硬上限。

acl_master 约每秒采样一次，连续两次达到或超过阈值记录 `high`，连续两次低于阈值记录 `recovered`。OOM 根据内核事件计数增量判定，只进入历史。单凭进程收到 SIGKILL 无法判断原因。

```sh
master_resource_ctl resource_alerts read
master_resource_ctl resource_history "$imap"
master_resource_ctl resource_audit "$imap"
```

`alert_notify_addr` 指向新版 master_monitor 的接收地址。它区分资源告警和进程死亡事件。未设置通知地址时，仍可通过 acl_master 日志和事件查询排查。Worker 的通知地址和收件人默认沿用服务的资源通知配置。

| 文件位置 | 用途 |
| --- | --- |
| `queue_directory/resource-alerts.jsonl` 和 `.1` | 保存告警与恢复历史。默认最多查询 256 条，`resource_history_ttl = 0` 表示不按时间淘汰。可改为 `7d` 等期限。 |
| `queue_directory/resource-policy.state` | 保存组和服务的永久、限时策略及最近的资源操作审计。 |
| `config_directory/.resource-move` | 整组和批量迁移的恢复日志。发生恢复冲突时先保留现场。 |

### OOM 范围与进程恢复

某个 Worker 先触及自己的内存硬上限时，内核在对应子树内选择回收对象。若先触及共享组上限，多个服务都可能成为候选。可在非关键服务中设置 `master_oom_score_adj = 500`，在关键服务中设置 `master_oom_score_adj = -500`。范围为 -1000～1000，降低评分可能需要额外权限。评分影响选择概率，无法保证固定顺序。调整后需重新启动相应 Worker。

不要在希望分别保护关键服务和非关键服务的共享组上随意开启 `resource_memory_oom_group = yes`。对隔离要求高的业务，应分别设置服务上限并合理规划祖先额度。组级 OOM 可能影响同组其他服务，系统级内存耗尽还可能影响业务子树之外的进程。

发生 OOM 后，检查触发层的 `memory.events.local` 和受害进程所属层的 `memory.events`。确认服务是否按其预启动、按需拉起和故障节流策略恢复。新 Worker 按当前服务和 Worker 默认值重新受限。若反复被杀，先排查启动峰值与共享组余量。

### Prometheus

master_web 的「Prometheus」页面直接读取当前节点的指标，无需另装 Prometheus。若需要历史曲线，再配置外部采集系统。可在节点本机验证导出结果。

```sh
sudo curl -fsS --unix-socket "$sock" http://localhost/metrics \
    | grep '^acl_master_resource_info' | head
```

若没有数据，先检查所选实例是否开启 `resource_prometheus = 1`，再确认已加载服务或组。`resource_monitor_all = 1` 可尝试为受管 cgroup 启用更多可用控制器，与指标导出开关用途不同。指标标签可能含配置路径，远程采集应限制访问范围。

## 异常退出与恢复

acl_master 异常退出后，内核不会因管理进程消失就自动撤销存活子进程的限制。进程退出后，空的 cgroup 目录也可能仍然存在。重启时，主进程获取实例锁，检查本实例遗留的 cgroup，再恢复未完成的迁移，随后加载服务。

| `resource_orphan_policy` | 发现旧进程时的处理方式 |
| --- | --- |
| `refuse`，默认 | 保留旧进程，阻止同一配置路径重复启动。 |
| `terminate` | 尝试发送 SIGTERM，等待超时后若仍存活，则跳过对应服务。 |
| `kill` | 先尝试正常终止，超时后再对仍属于目标范围的进程发送 SIGKILL。可能丢失处理中请求。 |
| `ignore` | 允许启动新进程，旧进程不会被自动接管，可能导致重复处理或端口冲突。 |

默认 `resource_orphan_timeout = 10` 秒，`resource_cleanup_interval = 60` 秒。启动时的旧进程检查仅覆盖可识别的受管 cgroup。应保持主配置目录、cgroup 根目录及服务路径稳定。若需要子进程随父进程退出，可评估服务级 `master_parent_death_signal = TERM`，它不能替代遗留进程检查。

## 验证与排查

在线调整前后各保存一次 `resource_stat` 结果，并在「服务详情」对照 PID。以下命令在默认 cgroup v2 挂载点下核对某个 Worker，先替换 PID。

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

按最初示例，独立 Worker 的 `cpu.max` 应为 `80000 100000`，`memory.max` 应为 `335544320`。其父目录是 IMAP 服务，CPU 和内存上限应分别为 `120000 100000` 和 `536870912`。这些预期值以没有额外策略覆盖、未执行后续调额示例为前提。

| 现象 | 建议检查顺序 |
| --- | --- |
| 保存后仍显示旧额度 | 确认是否仅保存，再查 `resource_overrides` 和祖先上限。页面的「待生效」「策略覆盖」「受上级限制」分别对应这三种情况。 |
| 组里没有目标服务 | 对照实际配置完整路径、磁盘上的 `master_resource_group` 和运行中的 `group_path`。已保存但未迁移时可执行在线迁移。 |
| 没有独立 Worker 行 | 检查是否配置了 Worker 额度或 Worker OOM 监控。只有服务总额时，多个进程默认共用一个目录。 |
| 请求返回 403 或 409 | 核对本机套接字身份、Web 权限、文件版本、目录权限、控制器、当前用量及进程清单。先解决冲突再重新预检查。 |
| 降低内存或任务上限失败 | 检查当前使用量和策略覆盖，先释放资源再降额。预检查后负载仍可能增长，应预留安全余量。 |
| 迁移后旧组仍占用内存 | 比对 `/proc/<PID>/cgroup`、新分配和原有内存释放情况，不要仅凭一次内存采样断定迁移失败。 |
| 主进程重启后某服务未启动 | 查看日志、旧 PID、`cgroup.events` 中的 `populated` 和迁移日志。确认旧进程归属后再决定如何处理。 |

## 源码阅读入口

| 模块 | 主要职责 |
| --- | --- |
| [main.cpp](../daemon/main.cpp)、[master_recovery.cpp](../daemon/master/master_recovery.cpp) | 实例锁、启动顺序、遗留进程处理和目录回收。 |
| [master_resource.cpp](../daemon/master/master_resource.cpp)、[master_spawn.cpp](../daemon/master/master_spawn.cpp) | 解析额度、构造层级、准备与加入 cgroup、启动及释放 Worker。 |
| [master_config_live.inc](../daemon/master/master_config_live.inc)、[master_policy.cpp](../daemon/master/master_policy.cpp) | 基础配置在线提交、策略合并、到期恢复及审计。 |
| [master_group.inc](../daemon/master/master_group.inc)、[master_migrate.inc](../daemon/master/master_migrate.inc)、[master_batch.inc](../daemon/master/master_batch.inc) | 组文件管理、迁移预检查、PID 切换、提交与回滚。 |
| [master_stats.cpp](../daemon/master/master_stats.cpp)、[master_alerts.cpp](../daemon/master/master_alerts.cpp) | 采样、超限判定、事件记录和历史保留。 |
| [resource_stat.cpp](../daemon/manage/action/resource_stat.cpp)、[prometheus.cpp](../daemon/manage/action/prometheus.cpp) | 管理接口、目标筛选与指标导出。 |
| [resource_query.cpp](../tools/master_ctl/resource_query.cpp)、[master_web](../tools/master_web/README.md) | 命令行参数、Web 入口和权限。 |

需要更完整的参数范围、告警报文及隔离环境测试方法，可继续阅读[资源限制参考](resource_limits.md)。OOM 压力测试、强制退出和故障注入只应在专用测试实例中进行。
