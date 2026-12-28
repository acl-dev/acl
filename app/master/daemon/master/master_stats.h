#pragma once

#include <string>
#include <vector>
#include <map>

// Only paths taken from live bindings are eligible for kernel reads.
struct ResourceTarget {
	std::string group, group_path, conf, path, score, base_fields;
	int pid, services, direct_services, workers;
	std::string parent_group() const
	{
		size_t pos = group_path.rfind('/');
		if (pos == std::string::npos)
			return "";
		size_t start = group_path.rfind('/', pos - 1) + 1;
		return group_path.substr(start, pos - start);
	}
	ResourceTarget() : pid(0), services(0), direct_services(0), workers(0)
	{
	}
};

void master_resource_targets(std::vector<ResourceTarget> &);
struct ResourceAlerts {
	int pid, cpu, memory, tasks;
	const char *kind() const
	{
		return pid ? "worker" : is_group ? "group" : "service";
	}
	bool oom, is_group, has_workers;
	std::string group, group_path, conf, executable, version, address,
		recipients;

	ResourceAlerts()
	    : pid(0), cpu(0), memory(0), tasks(0), oom(false), is_group(false),
	      has_workers(false)
	{
	}
};

typedef std::map<std::string, std::string> ResourceSettings;
struct ResourceLimits {
	ResourceSettings configured, effective;
	unsigned generation;
	ResourceLimits() : generation(0) {}
};

struct ResourceChange {
	std::string key, mode, source, reason;
	ResourceSettings patch;
	long long ttl;
	bool reset;
	ResourceChange() : ttl(0), reset(false) {}
};
bool master_merge_limits(ResourceSettings &, const ResourceSettings &);
int master_apply_limits(
	const ResourceTarget &, ResourceSettings &, const char *&);
bool master_policy_compose(const std::string &, ResourceSettings &);
void master_policy_move(const std::string &, const std::string &);
bool master_topology_audit(const std::string &, const std::string &,
	const std::string &, const std::string &, int, const std::string &,
	const std::string &tx = "", const std::string &before = "",
	const std::string &after = "");
void master_policy_init();
bool master_policy_saved(const std::string &);
bool master_policy_start(const std::string &, ResourceSettings &);
void master_policy_bound(
	const std::string &, const std::string &, const ResourceSettings &);
void master_policy_end(const std::string &, const std::string &path = "");
void master_policy_tick();
std::string master_policy_key(const ResourceTarget &);
void master_policy_info(const ResourceTarget &, acl::json_node &);
void master_policy_rejected(const ResourceChange &, const char *);
int master_policy_change(const ResourceChange &, const char *&);
void master_policy_query(
	bool, const std::string &, acl::json &, acl::json_node &);
ResourceLimits *master_live_limits(const std::string &);
void master_monitor_attach(const std::string &, const ResourceAlerts &,
	const ResourceSettings &, unsigned);
void master_monitor_set_pid(const std::string &, int);
void master_monitor_detach(const std::string &);
void master_resource_stats(
	const ResourceTarget &, acl::json_node &, bool detail);

// Only sustained threshold violations have a current state. OOM events are
// instantaneous. The history is independent of notification delivery.
struct ResourceEvent {
	int pid;
	long long timestamp;
	std::string kind, group, group_path, conf, event, metric;
	double usage;
	int threshold;
	long long oom, kills, groups, local;

	ResourceEvent();
	ResourceEvent(const ResourceAlerts &, const char *, const char *,
		double, int, long long);
	ResourceEvent(const ResourceAlerts &, long long, long long, long long,
		long long);
	void write(acl::json_node &) const;
};

void master_record_event(const ResourceEvent &);
void master_alerts(std::vector<ResourceEvent> &);
void master_alert_history(std::vector<ResourceEvent> &);
void master_history_configure();
void master_prometheus(acl::string &);
