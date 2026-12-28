# ACL 安装包

在对应的打包目录中执行 `make`，默认依次构建 `acl-libs` 和
`acl-master`。指定 `PKG_NAME` 可以只构建其中一个包。

```sh
cd packaging/deb  # 也可选择 packaging/rpm 或 packaging/macos
make
make PKG_NAME=acl-libs
make PKG_NAME=acl-master
```

`acl-master` 将 master_web 的页面、图标、样式和脚本安装到
`/opt/soft/acl-master/conf/web/`。更新静态文件后刷新浏览器即可。

从 3.5.5-12 起，三种 `acl-master` 安装包均将 `app/master/doc/*.md`
安装到 `/opt/soft/acl-master/doc/`。安装后可从 `README.md`（中文）
或 `README_EN.md`（英文）查阅文档索引。

RPM 的源码归档取自 Git HEAD，`acl-master` 的安装脚本和 Markdown
文档使用当前工作区版本。三个平台分别从
`rpm/acl-libs.spec` 和 `rpm/acl-master.spec` 读取对应包的版本号和发行号。

## 首次安装 acl-master

安装根目录为 `/opt/soft/acl-master`。安装脚本在目标机创建
`conf/master_web.access`，权限为 0600。升级时沿用已有访问文件。
请在可信终端查看该文件中 `user admin` 行的第 5 列，使用该令牌
登录。若主配置自定义了 `manage_addr`，请同步调整访问文件中的
`node local` 地址。

从 3.5.5-8 开始，acl_master 启动或重载时自动扫描 `conf/service/`
下的三个服务配置。无需在 `services.cf` 中重复登记。

| 程序 | 配置文件 | 默认监听 |
| --- | --- | --- |
| `libexec/master_ctld` | `master_ctld.cf` | `127.0.0.1:8290` 和 `var/public/master_ctld.sock` |
| `libexec/master_monitor` | `master_monitor.cf` | `var/public/monitor.sock` |
| `sbin/master_web` | `master_web.cf` | `127.0.0.1:8088` |

默认将进程退出事件的转发地址设为本机 `127.0.0.1:8390`。
资源告警会记入 `var/log/master_monitor`，外部转发需另行配置
`resource_guard_manager`。macOS 安装脚本仅在服务配置缺失时复制默认模板。

默认访问地址为 <http://127.0.0.1:8088/>。可用以下命令检查响应。

```sh
curl -fsS http://127.0.0.1:8088/health
```

远程访问和权限配置见 [master_web 使用说明](../app/master/tools/master_web/README.md)。

## Prometheus 指标

从 3.5.5-11 起，DEB、RPM 和 macOS 全新安装的 `conf/main.cf` 默认设置
`resource_prometheus = 1`。启动后登录 master_web 即可查看 Prometheus
页面。指标沿用管理套接字，不新增监听端口。独立源码部署仍默认关闭。

升级保留原有 `main.cf`，包括注释掉或未设置此选项的配置。如需手动启用，
请参阅 [指标启用说明](../app/master/tools/master_web/README.md#首次启用-prometheus-指标)。

## 资源组和配置管理

从 3.5.5-6 开始，全新安装会启用本机资源组目录。安装脚本在目标机
生成管理策略文件。默认设置只向全局管理员开放配置编辑，不自动授予
服务发布权限。访问令牌不随安装包分发。

| 路径 | 初始内容 |
| --- | --- |
| `conf/main.cf` | 启用 `resource_group_directory = /opt/soft/acl-master/conf/resource` |
| `conf/resource/` | 空目录，权限 0700 |
| `conf/master_web.access.deploy` | `groups local /opt/soft/acl-master/conf/resource` |

Web 通过本机 Unix 管理套接字自动发现主配置和已加载的服务配置，包括外部服务。
升级保留已有访问文件、部署策略和资源组文件。
升级后请核对其中的 `resource_group_directory`
和部署策略的 `groups local` 指向同一绝对目录。已有策略和编辑清单
即使为空也不会自动扩权。修改主配置后，请重载对应的 acl_master 实例。
Linux 在线调额和迁移依赖 cgroup v2。macOS 提供资源组文件管理。

从 3.5.5-9 开始，安装和升级时会移除 `conf`、`conf/service` 的组写和其他用户写权限，
保留原有的更严格权限。在线迁移需要在服务目录中暂存新配置，批量迁移还要在
`conf` 下保存回滚日志。两个目录应归运行 acl_master 的用户所有。
全局管理员可以在线迁移已加载且无需审批或自定义发布的本机服务，无需配置重启权限。
配置中的归属与实际归属不一致时，可在 Web 页面点击“立即生效”。

## 验证

将安装包解开后，可直接比对文档清单、内容和权限。此检查无需启动服务。

```sh
python3 packaging/tests/master_docs.py /path/to/test-root/opt/soft/acl-master
```

对已完成初始化的全新隔离安装目录运行以下脚本。它复制配置与可执行文件，
切换到临时工作目录、Unix 套接字和回环端口，启动测试实例，验证资源组
创建、修改、删除，以及配置备份、保存、冲突拒绝和回滚。Linux 需要有权
管理测试 cgroup。脚本会将测试实例的 master_ctld 和 master_monitor 批量迁入
tools，核验 PID 与内核 CPU 额度，随后分别迁出，并通过临时服务验证父组额度。请勿指向运行中的实例。

```sh
python3 packaging/tests/master_web.py /path/to/test-root/opt/soft/acl-master
```

## DEB 缺失配置恢复

从 3.5.5-10 开始，DEB 只把五个配置模板安装到
`/usr/share/acl-master/defaults`。安装后脚本在初始化 Web 之前
补齐缺失的 `main.cf`、`main.cf.cn` 和三个服务配置。正式配置由安装
脚本创建，不再由 dpkg 交互式合并。已有普通文件保持原样，升级时请按需
对照模板添加新参数。若需停用服务，请设置 `master_disable = yes`，
避免重装时恢复已删除的文件。缺失的凭据会重新生成，无法还原原令牌。

在支持非特权用户命名空间且已安装 busybox-static 的 Ubuntu 上，可用普通
账号运行回归测试。脚本在临时根目录中执行 dpkg，不调用宿主机的服务管理器。

```sh
bash packaging/tests/deb_reinstall.sh packaging/deb/acl-master_3.5.5-{10,11}_amd64.deb
```
