#pragma once

#include <string>
#include <vector>

// Only paths taken from live bindings are eligible for kernel reads.
struct ResourceTarget {
	std::string group, conf, path, score;
	int services, workers;
	ResourceTarget() : services(0), workers(0) {}
};

void master_resource_targets(std::vector<ResourceTarget> &);
struct ResourceAlerts {
	int cpu, memory, tasks;
	bool oom, is_group;
	std::string group, conf, executable, version, address, recipients;

	ResourceAlerts() : cpu(0), memory(0), tasks(0), oom(false), is_group(false) {}
};

void master_monitor_attach(const std::string &, const ResourceAlerts &);
void master_monitor_detach(const std::string &);
void master_resource_stats(const ResourceTarget &, acl::json_node &, bool detail);

// Only sustained threshold violations have a current state. OOM events are
// instantaneous. The history is independent of notification delivery.
struct ResourceEvent {
	long long timestamp;
	std::string kind, group, conf, event, metric;
	double usage;
	int threshold;
	long long oom, kills, groups, local;

	ResourceEvent();
	ResourceEvent(const ResourceAlerts &, const char *, const char *, double, int, long long);
	ResourceEvent(const ResourceAlerts &, long long, long long, long long, long long);
	void write(acl::json_node &) const;
};

void master_record_event(const ResourceEvent &);
void master_alerts(std::vector<ResourceEvent> &);
void master_alert_history(std::vector<ResourceEvent> &);
void master_history_configure();
void master_prometheus(acl::string &);
