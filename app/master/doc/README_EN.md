# acl_master documentation

[简体中文](README.md) | **English**

`acl_master` starts and supervises service processes. Manage services through the `master_web` console, the `master_ctl` command line or the native management API.

## Guides and references

| Document | What it covers |
| --- | --- |
| [master_web installation and operations guide](master_web_EN.md) | Install the console, sign in, grant access and connect remote nodes. Manage services, compare and restore configurations, approve releases and run canary deployments with health checks. |
| [master_ctl command-line guide](master_ctl_EN.md) | Inspect and control services with one-shot commands or interactive sessions. Examples cover live quota changes, group migration, alert queries and scripting. |
| [Managing child process resources](resource_management_EN.md) | Follow a mail service example to see how Linux cgroup v2 enforces group, service and individual worker limits together. Configure and verify limits at each level. |
| [Resource groups and service limits reference](resource_limits_EN.md) | Look up configuration keys, units, ranges and kernel files. Covers policy persistence, OOM handling, crash recovery, alert delivery, Prometheus metrics and integration tests. |
| [acl_master management protocol](protocol_EN.md) | Inspect HTTP requests, JSON fields and response statuses for the native API. Examples cover service control, resource queries, quota changes and migrations. |

## Common tasks

- **Get started** with [installation and first login](master_web_EN.md#installation-and-first-login) or [connect and list services from the command line](master_ctl_EN.md#1-first-connection).
- **Configure resource limits** by running [environment checks](resource_management_EN.md#environment-checks), then consulting the [configuration examples](resource_management_EN.md#configuration-file-examples) and [key reference](resource_limits_EN.md#configuration-keys).
- **Adjust a running service** with a [timed override](master_ctl_EN.md#6-temporary-timed-and-permanent-overrides) for a traffic peak or [apply base settings live](master_ctl_EN.md#7-apply-base-configuration-live) to change service defaults.
- **Investigate out-of-memory (OOM) events** by checking [active alerts and history](resource_limits_EN.md#query-active-alerts-and-history) and reviewing [how the kernel selects a victim within a group](resource_limits_EN.md#oom-victim-selection-within-a-group).
